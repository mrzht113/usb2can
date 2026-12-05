/*
 * GD32C113 CANopen 主站任务（CANopenNode v4，经典 CAN 1 Mbit/s，CAN0 + CAN1 双路）：
 *   - 固定节点 ID = 1（0x01），发送主站心跳（0x701，1 s）与可选 SYNC（0x80）
 *   - 自动发现总线从站（监听 0x701..0x77F 心跳，最多 16 个从站，3 s 离线超时）
 *   - 新从站上线后自动用 SDO Client 读取 0x1008（设备名）、0x1018:02（产品码）、0x1F56:01（CRC32）
 *   - 自动 NMT 启动 Pre-Op 从站（非 Bootloader），可通过 autostart off 关闭
 *   - 监听所有在线从站的 TPDO1（0x180+ID）与 EMCY（0x080+ID）
 *   - 周期下发 RPDO1（0x200+ID）联动控制从站 LED1~8（DO）与 DAC（AO）：
 *       * 主站 P1 跳线全开：自动流水跑马灯 + 主站电位器 → 从站 DAC
 *       * 主站 P1 跳线非 0：主站 P1 跳线直接镜像控制从站 LED1~8 + 主站电位器 → 从站 DAC
 *   - USART0（115200 8N1）交互命令行：help / list / nmt / do / ao / sdor / sdow / demo / autostart / sync / ota
 *   - 同时保留自身 SDO 服务器与 CiA 302-3 OTA（0x1F51:01 = 0x00/0x80 进 Bootloader）
 */
#include "app.h"
#include "gd32c11x.h"
#include "board.h"
#include "bsp_can.h"
#include "systick.h"
#include "boot_shared.h"

#include "CANopen.h"
#include "OD.h"

#include "FreeRTOS.h"
#include "task.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIRST_HB_TIME_MS      500U
#define SDO_SRV_TIMEOUT_MS    1000U
#define SDO_CLI_TIMEOUT_MS    500U
#define CAN_LED_US            20000U
#define SLAVE_TIMEOUT_US      3500000U
#define RPDO_PERIOD_US        200000U
#define MAX_SLAVES            16U
#define UART_RX_RING          128U

typedef struct {
    uint8_t  used;
    uint8_t  online;
    uint8_t  node_id;
    uint8_t  nmt_state;       /* 0x00 Bootup, 0x04 Stopped, 0x05 Op, 0x7F Pre-Op */
    uint8_t  is_bootloader;
    uint8_t  id_step;         /* 0=待查1008, 1=待查1018:02, 2=待查1F56:01, 3=完成 */
    uint64_t last_hb_us;
    uint64_t last_tpdo_us;
    /* 从站 TPDO1 过程数据 */
    uint8_t  di;
    uint8_t  do_rb;
    int16_t  ai_adc;
    int16_t  ao_dac;
    uint8_t  flags;
    uint8_t  bus_alive;
    /* 从站识别信息（SDO 读取） */
    char     dev_name[28];
    uint32_t product_code;
    uint32_t app_crc32;
    /* EMCY 统计 */
    uint16_t emcy_count;
    uint16_t last_emcy_code;
} slave_info_t;

/* SDO Client 事务状态 */
typedef enum {
    SDO_JOB_NONE = 0,
    SDO_JOB_CLI_READ,
    SDO_JOB_CLI_WRITE,
    SDO_JOB_AUTO_ID
} sdo_job_kind_t;

typedef struct {
    sdo_job_kind_t kind;
    uint8_t  node_id;
    uint8_t  slave_idx;
    uint8_t  id_step;
    uint16_t index;
    uint8_t  subindex;
    uint8_t  buf[48];
    size_t   len;
    uint8_t  is_ota_cmd;
} sdo_job_t;

static CO_t *s_co;
static uint64_t s_last_us;
static uint64_t s_can_act_us;
static uint64_t s_reset_at_us;
static uint8_t  s_reset_to_bl;

static slave_info_t s_slaves[MAX_SLAVES];
static sdo_job_t    s_sdo;

static uint8_t  s_demo_en = 1U;
static uint8_t  s_autostart_en = 1U;
static uint8_t  s_demo_step = 0U;

/* 远程接管（OD 0x2002:01）：1 = 让出总线（停 demo RPDO / SYNC / SDO 轮询） */
static uint8_t  s_master_hold = 0U;
static uint8_t  s_master_hold_prev = 0U;
static uint32_t s_sync_saved_us = 0U;

static OD_extension_t s_ext_1f50;
static OD_extension_t s_ext_1f51;

/* USART0 RX 环形缓冲 */
static volatile uint8_t s_rx_buf[UART_RX_RING];
static volatile uint8_t s_rx_head, s_rx_tail;
static char s_cli_line[96];
static uint8_t s_cli_pos;

/* ---------------------------------------------------------------- USART0 接收中断 */

void USART0_IRQHandler(void)
{
    if (usart_interrupt_flag_get(USART0, USART_INT_FLAG_RBNE) != RESET)
    {
        uint8_t ch = (uint8_t)usart_data_receive(USART0);
        uint8_t next = (uint8_t)((s_rx_head + 1U) & (UART_RX_RING - 1U));
        if (next != s_rx_tail)
        {
            s_rx_buf[s_rx_head] = ch;
            s_rx_head = next;
        }
    }
}

static int uart_getc(uint8_t *ch)
{
    if (s_rx_tail == s_rx_head)
        return 0;
    *ch = s_rx_buf[s_rx_tail];
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) & (UART_RX_RING - 1U));
    return 1;
}

/* ---------------------------------------------------------------- 辅助函数 */

static const char *nmt_state_name(uint8_t st)
{
    switch (st)
    {
    case 0x00U: return "BOOTUP";
    case 0x04U: return "STOPPED";
    case 0x05U: return "OPERATIONAL";
    case 0x7FU: return "PRE-OP";
    default:    return "UNKNOWN";
    }
}

/* 向双路 CAN 发送标准帧（与 CO_driver 一致：活跃总线发，未接总线不阻塞） */
static void master_can_tx(uint16_t std_id, const uint8_t *data, uint8_t len)
{
    const uint64_t now = micros64();
    int sent = 0;
    if (bsp_can_send_std(0U, std_id, 0U, data, len))
        sent = 1;
    if (bsp_can_send_std(1U, std_id, 0U, data, len))
        sent = 1;
    if (sent)
        s_can_act_us = now;
}

/* 发送 NMT 控制命令（node_id == 0 为全体广播，避免把自己也切到 STOPPED） */
static void master_send_nmt(uint8_t cmd, uint8_t node_id)
{
    if (node_id == 0U)
    {
        uint8_t d[2];
        d[0] = cmd;
        d[1] = 0U;
        master_can_tx(0x000U, d, 2U);
    }
    else
    {
        (void)CO_NMT_sendCommand(s_co->NMT, (CO_NMT_command_t)cmd, node_id);
    }
}

/* 向指定从站发送 RPDO1（0x200 + id）：DO(u8), AO(i16), LED_MODE(u8) */
static void master_send_rpdo1(uint8_t slave_id, uint8_t do_bits, uint16_t ao_dac, uint8_t led_mode)
{
    uint8_t d[4];
    d[0] = do_bits;
    d[1] = (uint8_t)(ao_dac & 0xFFU);
    d[2] = (uint8_t)((ao_dac >> 8) & 0xFFU);
    d[3] = led_mode;
    master_can_tx((uint16_t)(0x200U + slave_id), d, 4U);
}

static slave_info_t *find_slave(uint8_t node_id, int create)
{
    uint32_t i;
    slave_info_t *free_slot = NULL;
    for (i = 0U; i < MAX_SLAVES; i++)
    {
        if (s_slaves[i].used && s_slaves[i].node_id == node_id)
            return &s_slaves[i];
        if (!s_slaves[i].used && free_slot == NULL)
            free_slot = &s_slaves[i];
    }
    if (create && free_slot != NULL)
    {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->used = 1U;
        free_slot->node_id = node_id;
        return free_slot;
    }
    return NULL;
}

/* ---------------------------------------------------------------- 自身 OTA 交接（CiA 302-3） */

static void write_handoff_enter_bl(void)
{
    boot_handoff_t h;
    memset(&h, 0, sizeof(h));
    h.magic = BOOT_HANDOFF_MAGIC;
    h.node_id = MASTER_NODE_ID;
    h.reason = BOOT_REASON_OTA;
    h.check = boot_crc32(0U, (const uint8_t *)&h, (uint32_t)((const uint8_t *)&h.check - (const uint8_t *)&h));
    memcpy((void *)BOOT_HANDOFF, &h, sizeof(h));
    __DSB();
}

static ODR_t od_write_1f50(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    (void)stream;
    (void)buf;
    (void)count;
    if (countWritten != NULL)
        *countWritten = 0U;
    return ODR_DATA_DEV_STATE;
}

static ODR_t od_write_1f51(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    uint8_t cmd;
    if (stream == NULL || buf == NULL || count != 1U)
        return ODR_TYPE_MISMATCH;
    if (stream->subIndex != 1U)
        return ODR_SUB_NOT_EXIST;

    cmd = *(const uint8_t *)buf;
    if (cmd == CO_OTA_CTRL_STOP || cmd == CO_OTA_CTRL_ENTER_BL)
    {
#if FW_RELEASE
        OD_RAM.x1F51_programControl[0] = cmd;
        s_reset_to_bl = 1U;
        s_reset_at_us = micros64() + 200000U;
        if (countWritten != NULL)
            *countWritten = 1U;
        return ODR_OK;
#else
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_UNSUPPORTED;
        return ODR_UNSUPP_ACCESS;
#endif
    }
    if (cmd == CO_OTA_CTRL_RESET)
    {
        OD_RAM.x1F51_programControl[0] = cmd;
        s_reset_to_bl = 0U;
        s_reset_at_us = micros64() + 200000U;
        if (countWritten != NULL)
            *countWritten = 1U;
        return ODR_OK;
    }
    return ODR_INVALID_VALUE;
}

/* ---------------------------------------------------------------- 非阻塞 SDO Client */

static int sdo_start_upload(sdo_job_kind_t kind, uint8_t node_id, uint16_t index, uint8_t sub,
                            uint8_t slave_idx, uint8_t id_step)
{
    CO_SDO_return_t r;
    if (s_sdo.kind != SDO_JOB_NONE || node_id == 0U || node_id > 127U || node_id == MASTER_NODE_ID)
        return -1;

    r = CO_SDOclient_setup(s_co->SDOclient, 0x600U + node_id, 0x580U + node_id, node_id);
    if (r != CO_SDO_RT_ok_communicationEnd)
        return -2;
    r = CO_SDOclientUploadInitiate(s_co->SDOclient, index, sub, SDO_CLI_TIMEOUT_MS, false);
    if (r != CO_SDO_RT_ok_communicationEnd)
    {
        CO_SDOclientClose(s_co->SDOclient);
        return -3;
    }

    memset(&s_sdo, 0, sizeof(s_sdo));
    s_sdo.kind = kind;
    s_sdo.node_id = node_id;
    s_sdo.slave_idx = slave_idx;
    s_sdo.id_step = id_step;
    s_sdo.index = index;
    s_sdo.subindex = sub;
    return 0;
}

static int sdo_start_download(uint8_t node_id, uint16_t index, uint8_t sub, const uint8_t *data, size_t len, uint8_t is_ota)
{
    CO_SDO_return_t r;
    if (s_sdo.kind != SDO_JOB_NONE || node_id == 0U || node_id > 127U || node_id == MASTER_NODE_ID || len == 0U || len > sizeof(s_sdo.buf))
        return -1;

    r = CO_SDOclient_setup(s_co->SDOclient, 0x600U + node_id, 0x580U + node_id, node_id);
    if (r != CO_SDO_RT_ok_communicationEnd)
        return -2;
    r = CO_SDOclientDownloadInitiate(s_co->SDOclient, index, sub, len, SDO_CLI_TIMEOUT_MS, false);
    if (r != CO_SDO_RT_ok_communicationEnd)
    {
        CO_SDOclientClose(s_co->SDOclient);
        return -3;
    }
    (void)CO_SDOclientDownloadBufWrite(s_co->SDOclient, data, len);

    memset(&s_sdo, 0, sizeof(s_sdo));
    s_sdo.kind = SDO_JOB_CLI_WRITE;
    s_sdo.node_id = node_id;
    s_sdo.index = index;
    s_sdo.subindex = sub;
    s_sdo.len = len;
    s_sdo.is_ota_cmd = is_ota;
    return 0;
}

static void sdo_poll(uint32_t dt_us)
{
    CO_SDO_abortCode_t abort_code = CO_SDO_AB_NONE;
    size_t size_ind = 0U, size_tran = 0U;
    CO_SDO_return_t ret;

    if (s_sdo.kind == SDO_JOB_NONE)
    {
        /* 空闲时自动识别新上线的从站 */
        uint32_t i;
        for (i = 0U; i < MAX_SLAVES; i++)
        {
            slave_info_t *sl = &s_slaves[i];
            if (!sl->used || !sl->online || sl->id_step >= 3U)
                continue;
            if (sl->id_step == 0U)
                (void)sdo_start_upload(SDO_JOB_AUTO_ID, sl->node_id, 0x1008U, 0U, (uint8_t)i, 0U);
            else if (sl->id_step == 1U)
                (void)sdo_start_upload(SDO_JOB_AUTO_ID, sl->node_id, 0x1018U, 2U, (uint8_t)i, 1U);
            else if (sl->id_step == 2U)
                (void)sdo_start_upload(SDO_JOB_AUTO_ID, sl->node_id, 0x1F56U, 1U, (uint8_t)i, 2U);
            break;
        }
        return;
    }

    if (s_sdo.kind == SDO_JOB_CLI_WRITE)
    {
        ret = CO_SDOclientDownload(s_co->SDOclient, dt_us, false, false, &abort_code, &size_tran, NULL);
        if (ret > 0)
            return;
        CO_SDOclientClose(s_co->SDOclient);
        if (ret == CO_SDO_RT_ok_communicationEnd)
        {
            if (s_sdo.is_ota_cmd)
                printf("[ota] node %u accepted ENTER_BOOTLOADER (0x1F51:01)\r\n", s_sdo.node_id);
            else
                printf("[sdo] W node %u 0x%04X:%02X OK (%u B)\r\n",
                       s_sdo.node_id, s_sdo.index, s_sdo.subindex, (unsigned)size_tran);
        }
        else
        {
            printf("[sdo] W node %u 0x%04X:%02X FAIL (ret=%d abort=0x%08lX)\r\n",
                   s_sdo.node_id, s_sdo.index, s_sdo.subindex, (int)ret, (unsigned long)abort_code);
        }
        s_sdo.kind = SDO_JOB_NONE;
        return;
    }

    /* SDO Upload (CLI_READ 或 AUTO_ID) */
    ret = CO_SDOclientUpload(s_co->SDOclient, dt_us, false, &abort_code, &size_ind, &size_tran, NULL);
    if (ret == CO_SDO_RT_uploadDataBufferFull || ret == CO_SDO_RT_ok_communicationEnd)
    {
        if (s_sdo.len < sizeof(s_sdo.buf) - 1U)
        {
            size_t got = CO_SDOclientUploadBufRead(s_co->SDOclient, &s_sdo.buf[s_sdo.len],
                                                   sizeof(s_sdo.buf) - 1U - s_sdo.len);
            s_sdo.len += got;
        }
    }
    if (ret > 0)
        return;

    CO_SDOclientClose(s_co->SDOclient);
    if (s_sdo.kind == SDO_JOB_AUTO_ID)
    {
        slave_info_t *sl = &s_slaves[s_sdo.slave_idx];
        if (ret == CO_SDO_RT_ok_communicationEnd)
        {
            if (s_sdo.id_step == 0U)
            {
                size_t n = s_sdo.len < sizeof(sl->dev_name) - 1U ? s_sdo.len : sizeof(sl->dev_name) - 1U;
                memcpy(sl->dev_name, s_sdo.buf, n);
                sl->dev_name[n] = '\0';
                sl->is_bootloader = (strstr(sl->dev_name, "_BL") != NULL || strstr(sl->dev_name, "_MBL") != NULL) ? 1U : 0U;
            }
            else if (s_sdo.id_step == 1U && s_sdo.len >= 4U)
            {
                memcpy(&sl->product_code, s_sdo.buf, 4U);
            }
            else if (s_sdo.id_step == 2U && s_sdo.len >= 4U)
            {
                memcpy(&sl->app_crc32, s_sdo.buf, 4U);
            }
        }
        sl->id_step++;
        if (sl->id_step >= 3U)
        {
            printf("[mst] slave %u (0x%02X) identified: \"%s\" prod=0x%04lX crc=0x%08lX%s\r\n",
                   sl->node_id, sl->node_id, sl->dev_name[0] ? sl->dev_name : "?",
                   (unsigned long)sl->product_code, (unsigned long)sl->app_crc32,
                   sl->is_bootloader ? " [BOOTLOADER]" : "");
        }
    }
    else if (s_sdo.kind == SDO_JOB_CLI_READ)
    {
        if (ret == CO_SDO_RT_ok_communicationEnd)
        {
            uint32_t v = 0U;
            size_t k;
            printf("[sdo] R node %u 0x%04X:%02X (%u B):", s_sdo.node_id, s_sdo.index, s_sdo.subindex, (unsigned)s_sdo.len);
            if (s_sdo.len == 1U || s_sdo.len == 2U || s_sdo.len == 4U)
            {
                memcpy(&v, s_sdo.buf, s_sdo.len);
                printf(" 0x%0*lX (%lu)", (int)(s_sdo.len * 2U), (unsigned long)v, (unsigned long)v);
            }
            else
            {
                s_sdo.buf[s_sdo.len] = '\0';
                printf(" \"%s\" [", (const char *)s_sdo.buf);
                for (k = 0U; k < s_sdo.len; k++)
                    printf("%s%02X", k ? " " : "", s_sdo.buf[k]);
                printf("]");
            }
            printf("\r\n");
        }
        else
        {
            printf("[sdo] R node %u 0x%04X:%02X FAIL (ret=%d abort=0x%08lX)\r\n",
                   s_sdo.node_id, s_sdo.index, s_sdo.subindex, (int)ret, (unsigned long)abort_code);
        }
    }
    s_sdo.kind = SDO_JOB_NONE;
}

/* ---------------------------------------------------------------- 帧监听（心跳 / TPDO1 / EMCY） */

static void master_observe_frame(const bsp_can_frame_t *f, uint64_t now)
{
    uint16_t id = (uint16_t)(f->id & 0x07FFU);
    if (f->ext || f->rtr)
        return;

    /* 1. 从站心跳（0x701..0x77F，排除主站自身） */
    if (id > 0x700U && id <= 0x77FU && f->len >= 1U)
    {
        uint8_t nid = (uint8_t)(id - 0x700U);
        if (nid == MASTER_NODE_ID)
            return;
        {
            slave_info_t *sl = find_slave(nid, 1);
            if (sl != NULL)
            {
                uint8_t st = f->data[0] & 0x7FU;
                uint8_t was_online = sl->online;
                uint8_t prev_st = sl->nmt_state;
                sl->online = 1U;
                sl->nmt_state = st;
                sl->last_hb_us = now;
                if (!was_online)
                {
                    sl->id_step = 0U;
                    sl->dev_name[0] = '\0';
                    printf("[mst] slave %u (0x%02X) ONLINE, state=%s (0x%02X)\r\n",
                           nid, nid, nmt_state_name(st), st);
                }
                else if (st != prev_st)
                {
                    printf("[mst] slave %u state %s -> %s\r\n", nid, nmt_state_name(prev_st), nmt_state_name(st));
                    if (st == 0x00U)
                        sl->id_step = 0U; /* 复位重启后重新识别 */
                }
                /* 自动拉起 Pre-Op / Bootup 的非 Bootloader 从站 */
                if (s_autostart_en && !s_master_hold && !sl->is_bootloader && (st == 0x00U || st == 0x7FU))
                {
                    master_send_nmt(CO_NMT_ENTER_OPERATIONAL, nid);
                }
            }
        }
        return;
    }

    /* 2. 从站 TPDO1（0x181..0x1FF，8 字节：DI, DO, AI(i16), AO(i16), flags, busAlive） */
    if (id > 0x180U && id <= 0x1FFU && f->len >= 6U)
    {
        uint8_t nid = (uint8_t)(id - 0x180U);
        slave_info_t *sl = find_slave(nid, 0);
        if (sl != NULL)
        {
            sl->di = f->data[0];
            sl->do_rb = f->data[1];
            sl->ai_adc = (int16_t)(f->data[2] | ((uint16_t)f->data[3] << 8));
            sl->ao_dac = (int16_t)(f->data[4] | ((uint16_t)f->data[5] << 8));
            if (f->len >= 8U)
            {
                sl->flags = f->data[6];
                sl->bus_alive = f->data[7];
            }
            sl->last_tpdo_us = now;
        }
        return;
    }

    /* 3. 从站 EMCY（0x081..0x0FF，8 字节） */
    if (id > 0x080U && id <= 0x0FFU && f->len >= 3U)
    {
        uint8_t nid = (uint8_t)(id - 0x080U);
        slave_info_t *sl = find_slave(nid, 0);
        uint16_t eec = (uint16_t)(f->data[0] | ((uint16_t)f->data[1] << 8));
        if (sl != NULL)
        {
            sl->emcy_count++;
            sl->last_emcy_code = eec;
        }
        printf("[emcy] node %u code=0x%04X reg=0x%02X\r\n", nid, eec, f->data[2]);
    }
}

/* ---------------------------------------------------------------- USART0 命令行 */

static void cli_print_help(void)
{
    printf("\r\nCANopen Master CLI (Node %u, CAN0+CAN1 1M):\r\n"
           "  list / ls                          - list discovered slaves & IO\r\n"
           "  nmt <id|all> <start|stop|preop|reset|resetcomm>\r\n"
           "  do  <id|all> <hex> [auto]          - set slave LED1~8 via RPDO1\r\n"
           "  ao  <id|all> <0..4095>             - set slave DAC via RPDO1\r\n"
           "  sdor <id> <idx_hex> <sub_hex>      - SDO read (upload)\r\n"
           "  sdow <id> <idx_hex> <sub_hex> <1|2|4> <val_hex> - SDO write\r\n"
           "  demo <on|off>                      - toggle auto chaser/potentiometer link\r\n"
           "  autostart <on|off>                 - toggle auto NMT Start on Pre-Op\r\n"
           "  sync <period_ms>                   - set SYNC producer period (0=off)\r\n"
           "  ota <id>                           - command slave to enter bootloader\r\n",
           MASTER_NODE_ID);
}

static void cli_list_slaves(void)
{
    uint32_t i, cnt = 0U;
    printf("ID   State       Name                 Prod   DI   DO   AI   AO   Fl Bus EMCY\r\n");
    for (i = 0U; i < MAX_SLAVES; i++)
    {
        const slave_info_t *sl = &s_slaves[i];
        if (!sl->used)
            continue;
        cnt++;
        printf("%3u  %-11s %-20s %04lX   %02X   %02X %4d %4d   %02X  %X  %u\r\n",
               sl->node_id, sl->online ? nmt_state_name(sl->nmt_state) : "OFFLINE",
               sl->dev_name[0] ? sl->dev_name : "-", (unsigned long)sl->product_code,
               sl->di, sl->do_rb, (int)sl->ai_adc, (int)sl->ao_dac,
               sl->flags, sl->bus_alive, sl->emcy_count);
    }
    if (cnt == 0U)
        printf("(no slaves seen yet)\r\n");
}

static uint8_t parse_node_arg(const char *s)
{
    if (strcmp(s, "all") == 0)
        return 0U;
    return (uint8_t)strtoul(s, NULL, 0);
}

static void cli_exec(char *line)
{
    char *argv[8];
    int argc = 0;
    char *p = line;

    while (*p != '\0' && argc < 8)
    {
        while (*p != '\0' && isspace((unsigned char)*p))
            p++;
        if (*p == '\0')
            break;
        argv[argc++] = p;
        while (*p != '\0' && !isspace((unsigned char)*p))
            p++;
        if (*p != '\0')
            *p++ = '\0';
    }
    if (argc == 0)
        return;

    if (strcmp(argv[0], "help") == 0 || strcmp(argv[0], "?") == 0)
    {
        cli_print_help();
    }
    else if (strcmp(argv[0], "list") == 0 || strcmp(argv[0], "ls") == 0)
    {
        cli_list_slaves();
    }
    else if (strcmp(argv[0], "nmt") == 0 && argc >= 3)
    {
        uint8_t id = parse_node_arg(argv[1]);
        uint8_t cmd = 0U;
        if (strcmp(argv[2], "start") == 0)          cmd = CO_NMT_ENTER_OPERATIONAL;
        else if (strcmp(argv[2], "stop") == 0)     cmd = CO_NMT_ENTER_STOPPED;
        else if (strcmp(argv[2], "preop") == 0)    cmd = CO_NMT_ENTER_PRE_OPERATIONAL;
        else if (strcmp(argv[2], "reset") == 0)    cmd = CO_NMT_RESET_NODE;
        else if (strcmp(argv[2], "resetcomm") == 0) cmd = CO_NMT_RESET_COMMUNICATION;
        else { printf("unknown nmt cmd\r\n"); return; }
        master_send_nmt(cmd, id);
        printf("[nmt] sent %s to %s\r\n", argv[2], argv[1]);
    }
    else if (strcmp(argv[0], "do") == 0 && argc >= 3)
    {
        uint8_t id = parse_node_arg(argv[1]);
        uint8_t val = (uint8_t)strtoul(argv[2], NULL, 16);
        uint8_t mode = (argc >= 4 && strcmp(argv[3], "auto") == 0) ? 1U : 0U;
        uint32_t i;
        s_demo_en = 0U;
        g_app.master_do_out = val;
        if (id == 0U)
        {
            for (i = 0U; i < MAX_SLAVES; i++)
                if (s_slaves[i].used && s_slaves[i].online)
                    master_send_rpdo1(s_slaves[i].node_id, val, g_app.adc, mode);
        }
        else
        {
            master_send_rpdo1(id, val, g_app.adc, mode);
        }
        printf("[pdo] DO=0x%02X mode=%u -> %s (demo paused)\r\n", val, mode, argv[1]);
    }
    else if (strcmp(argv[0], "ao") == 0 && argc >= 3)
    {
        uint8_t id = parse_node_arg(argv[1]);
        uint16_t ao = (uint16_t)strtoul(argv[2], NULL, 0);
        uint32_t i;
        if (ao > 4095U) ao = 4095U;
        s_demo_en = 0U;
        if (id == 0U)
        {
            for (i = 0U; i < MAX_SLAVES; i++)
                if (s_slaves[i].used && s_slaves[i].online)
                    master_send_rpdo1(s_slaves[i].node_id, g_app.master_do_out, ao, 0U);
        }
        else
        {
            master_send_rpdo1(id, g_app.master_do_out, ao, 0U);
        }
        printf("[pdo] AO=%u -> %s (demo paused)\r\n", ao, argv[1]);
    }
    else if (strcmp(argv[0], "sdor") == 0 && argc >= 4)
    {
        uint8_t id = (uint8_t)strtoul(argv[1], NULL, 0);
        uint16_t idx = (uint16_t)strtoul(argv[2], NULL, 16);
        uint8_t sub = (uint8_t)strtoul(argv[3], NULL, 16);
        if (sdo_start_upload(SDO_JOB_CLI_READ, id, idx, sub, 0U, 0U) != 0)
            printf("[sdo] busy or invalid args\r\n");
    }
    else if (strcmp(argv[0], "sdow") == 0 && argc >= 6)
    {
        uint8_t id = (uint8_t)strtoul(argv[1], NULL, 0);
        uint16_t idx = (uint16_t)strtoul(argv[2], NULL, 16);
        uint8_t sub = (uint8_t)strtoul(argv[3], NULL, 16);
        uint32_t sz = strtoul(argv[4], NULL, 0);
        uint32_t val = strtoul(argv[5], NULL, 16);
        uint8_t d[4];
        if (sz != 1U && sz != 2U && sz != 4U) { printf("size must be 1, 2 or 4\r\n"); return; }
        memcpy(d, &val, sz);
        if (sdo_start_download(id, idx, sub, d, sz, 0U) != 0)
            printf("[sdo] busy or invalid args\r\n");
    }
    else if (strcmp(argv[0], "demo") == 0 && argc >= 2)
    {
        s_demo_en = (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "1") == 0) ? 1U : 0U;
        printf("[mst] demo=%s\r\n", s_demo_en ? "ON" : "OFF");
    }
    else if (strcmp(argv[0], "autostart") == 0 && argc >= 2)
    {
        s_autostart_en = (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "1") == 0) ? 1U : 0U;
        printf("[mst] autostart=%s\r\n", s_autostart_en ? "ON" : "OFF");
    }
    else if (strcmp(argv[0], "sync") == 0 && argc >= 2)
    {
        uint32_t ms = strtoul(argv[1], NULL, 0);
        uint32_t us = ms * 1000U;
        (void)OD_set_u32(OD_ENTRY_H1006, 0U, us, false);
        printf("[mst] SYNC period=%lu ms\r\n", (unsigned long)ms);
    }
    else if (strcmp(argv[0], "ota") == 0 && argc >= 2)
    {
        uint8_t id = (uint8_t)strtoul(argv[1], NULL, 0);
        uint8_t cmd = CO_OTA_CTRL_ENTER_BL;
        if (sdo_start_download(id, 0x1F51U, 1U, &cmd, 1U, 1U) != 0)
            printf("[ota] SDO busy or invalid node\r\n");
    }
    else
    {
        printf("unknown cmd (type 'help')\r\n");
    }
}

static void cli_poll(void)
{
    uint8_t ch;
    while (uart_getc(&ch))
    {
        if (ch == '\r' || ch == '\n')
        {
            if (s_cli_pos > 0U)
            {
                printf("\r\n");
                s_cli_line[s_cli_pos] = '\0';
                cli_exec(s_cli_line);
                s_cli_pos = 0U;
            }
        }
        else if (ch == '\b' || ch == 0x7FU)
        {
            if (s_cli_pos > 0U)
            {
                s_cli_pos--;
                printf("\b \b");
            }
        }
        else if (ch >= 0x20U && ch < 0x7FU && s_cli_pos < sizeof(s_cli_line) - 1U)
        {
            s_cli_line[s_cli_pos++] = (char)ch;
            putchar((int)ch);
        }
    }
}

/* ---------------------------------------------------------------- 协议栈初始化 */

static void sync_meta_to_od(void)
{
#if FW_RELEASE
    const boot_meta_t *m = (const boot_meta_t *)BOOT_META_ADDR;
    if (m->state == BOOT_META_VALID && m->state_check == ~BOOT_META_VALID)
    {
        OD_RAM.x1F56_programSoftwareId[0] = m->crc32;
        OD_RAM.x2001_masterStatus.appSize = m->size;
    }
    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
    OD_RAM.x2001_masterStatus.fwMode = 1U;
#else
    OD_RAM.x1F56_programSoftwareId[0] = 0U;
    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_UNSUPPORTED;
    OD_RAM.x2001_masterStatus.appSize = 0U;
    OD_RAM.x2001_masterStatus.fwMode = 0U;
#endif
}

static void co_start(void)
{
    uint32_t err_info = 0U, heap_used = 0U;
    uint8_t uid[12];

    if (s_co == NULL)
    {
        s_co = CO_new(NULL, &heap_used);
        board_uid(uid);
        OD_PERSIST_COMM.x1018_identity.serialNumber = boot_crc32(0U, uid, sizeof(uid));
        sync_meta_to_od();

        s_ext_1f50.object = NULL;
        s_ext_1f50.read = NULL;
        s_ext_1f50.write = od_write_1f50;
        (void)OD_extension_init(OD_ENTRY_H1F50, &s_ext_1f50);

        s_ext_1f51.object = NULL;
        s_ext_1f51.read = OD_readOriginal;
        s_ext_1f51.write = od_write_1f51;
        (void)OD_extension_init(OD_ENTRY_H1F51, &s_ext_1f51);
    }

    s_co->CANmodule->CANnormal = false;
    CO_CANsetConfigurationMode(NULL);
    CO_CANmodule_disable(s_co->CANmodule);

    (void)CO_CANinit(s_co, NULL, 1000U);
    (void)CO_CANopenInit(s_co, NULL, NULL, OD, NULL, CO_NMT_STARTUP_TO_OPERATIONAL,
                         FIRST_HB_TIME_MS, SDO_SRV_TIMEOUT_MS, 0U, false, MASTER_NODE_ID, &err_info);
    CO_CANsetNormalMode(s_co->CANmodule);
}

/* ---------------------------------------------------------------- 主站任务主循环 */

void canopen_task(void *arg)
{
    uint64_t next_rpdo_us = 0U;
    (void)arg;

    while (!g_app.io_ready)
        vTaskDelay(pdMS_TO_TICKS(5));

    /* 打开 USART0 接收中断供 CLI 使用 */
    usart_interrupt_enable(USART0, USART_INT_RBNE);
    nvic_irq_enable(USART0_IRQn, 6U, 0U);

    bsp_can_init();
    co_start();
    s_last_us = micros64();
    next_rpdo_us = s_last_us + 500000U;

    printf("[canopen] MASTER ready, node-ID %u, CAN0 + CAN1 1 Mbit/s (type 'help')\r\n", MASTER_NODE_ID);
    /* 上电广播一次 NMT Start，拉起总线上已等待的从站 */
    master_send_nmt(CO_NMT_ENTER_OPERATIONAL, 0U);

    for (;;)
    {
        bsp_can_frame_t f;
        const uint64_t now = micros64();
        uint32_t dt_us, i;
        uint8_t online_cnt = 0U;
        CO_NMT_reset_cmd_t reset;

        /* 1. 接收 CAN 帧：主站监听从站心跳/TPDO1/EMCY + 送入 CANopenNode 协议栈 */
        while (bsp_can_recv(&f))
        {
            s_can_act_us = now;
            if (!f.ext)
            {
                master_observe_frame(&f, now);
                co_driver_receive(s_co->CANmodule, (uint16_t)f.id, f.rtr ? true : false, f.len, f.data);
            }
        }

        /* 2. 检查从站心跳超时 & 统计在线数 */
        for (i = 0U; i < MAX_SLAVES; i++)
        {
            if (s_slaves[i].used && s_slaves[i].online)
            {
                if (now - s_slaves[i].last_hb_us > SLAVE_TIMEOUT_US)
                {
                    s_slaves[i].online = 0U;
                    printf("[mst] slave %u (0x%02X) OFFLINE (timeout)\r\n",
                           s_slaves[i].node_id, s_slaves[i].node_id);
                }
                else
                {
                    online_cnt++;
                    /* 把第一个在线从站的 AI 电位器值镜像到主站本地 DAC */
                    if (online_cnt == 1U && s_slaves[i].last_tpdo_us != 0U)
                    {
                        int16_t ai = s_slaves[i].ai_adc;
                        g_app.dac_cmd = (ai < 0) ? 0U : (uint16_t)ai;
                    }
                }
            }
        }
        g_app.online_slaves = online_cnt;

        /* 3. 更新主站自身 OD 状态 */
        OD_RAM.x2000_bootCount = g_app.boot_count;
        OD_RAM.x2001_masterStatus.flags = g_app.flags;
        OD_RAM.x2001_masterStatus.busAlive = (uint8_t)((bsp_can_alive(0U, now) ? 1U : 0U)
                                                       | (bsp_can_alive(1U, now) ? 2U : 0U));
        OD_RAM.x2001_masterStatus.onlineSlaves = online_cnt;

        /* 3b. 远程接管：上位机写 0x2002:01=1 后让出总线（停 demo RPDO / SYNC / SDO 轮询），
         *     心跳和 SDO 服务器保持，写回 0 恢复。 */
        {
            const uint8_t hold = (OD_RAM.x2002_masterControl != 0U) ? 1U : 0U;
            if (hold != s_master_hold_prev)
            {
                if (hold)
                {
                    s_sync_saved_us = OD_PERSIST_COMM.x1006_communicationCyclePeriod;
                    (void)OD_set_u32(OD_ENTRY_H1006, 0U, 0U, false);
                    printf("[mst] TAKEOVER: demo/SYNC/SDO paused by host\r\n");
                }
                else
                {
                    (void)OD_set_u32(OD_ENTRY_H1006, 0U, s_sync_saved_us, false);
                    printf("[mst] RELEASE: master resumed\r\n");
                }
                s_master_hold_prev = hold;
            }
            s_master_hold = hold;
        }

        /* 4. 协议栈周期推进（NMT/HB、SDO Server、SYNC Producer） */
        dt_us = (uint32_t)(now - s_last_us);
        s_last_us = now;
        if (dt_us > 100000U)
            dt_us = 100000U;

        reset = CO_process(s_co, false, dt_us, NULL);
        if (s_co->nodeIdUnconfigured == false)
        {
            (void)CO_process_SYNC(s_co, dt_us, NULL);
        }

        /* 5. SDO Client 轮询（自动识别从站 + 手动 CLI SDO），接管期间暂停 */
        if (!s_master_hold)
            sdo_poll(dt_us);

        /* 6. 周期下发 RPDO1 联动控制所有处于 OPERATIONAL 的非 Bootloader 从站 */
        if (s_demo_en && !s_master_hold && now >= next_rpdo_us)
        {
            next_rpdo_us = now + RPDO_PERIOD_US;
            if (online_cnt > 0U)
            {
                uint8_t do_val;
                if (g_app.di_bits != 0U)
                    do_val = g_app.di_bits; /* 主站 P1 跳线直接镜像控制从站 LED1~8 */
                else
                    do_val = (uint8_t)(1U << (s_demo_step++ & 7U)); /* 8 位流水跑马灯 */
                g_app.master_do_out = do_val;

                for (i = 0U; i < MAX_SLAVES; i++)
                {
                    if (s_slaves[i].used && s_slaves[i].online && !s_slaves[i].is_bootloader
                        && s_slaves[i].nmt_state == CO_NMT_OPERATIONAL)
                    {
                        master_send_rpdo1(s_slaves[i].node_id, do_val, g_app.adc, 0U);
                    }
                }
            }
        }

        /* 7. 处理 USART0 交互命令 */
        cli_poll();

        /* 8. NMT 复位处理 */
        if (reset == CO_RESET_COMM)
        {
            co_start();
        }
        else if (reset == CO_RESET_APP)
        {
            s_reset_to_bl = 0U;
            s_reset_at_us = now + 50000U;
        }

        /* 9. 刷新 CAN 队列与指示灯 */
        co_driver_flush(s_co->CANmodule);
        bsp_can_poll(now);
        if (co_driver_last_tx_us() > s_can_act_us)
            s_can_act_us = co_driver_last_tx_us();
        board_led_can((now - s_can_act_us) < CAN_LED_US);

        if (s_reset_at_us != 0U && now >= s_reset_at_us)
        {
            if (s_reset_to_bl)
                write_handoff_enter_bl();
            NVIC_SystemReset();
        }

        vTaskDelay(1);
    }
}
