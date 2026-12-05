/*
 * Cyphal/CAN 节点（libcanard v5 + o1heap），经典 CAN 1 Mbit/s，CAN0 + CAN1 冗余双总线（接一路也行）。
 *
 *   7509 Heartbeat       1 s。健康：9555 或 EEPROM 故障 → ADVISORY；厂商状态字节 = 最近 3 s 见到的其它节点数
 *   1100 状态（发布）    100 ms，12 字节：u16 ADC、u16 DAC、u8 LED、u8 跳线/输入、u32 上电次数、u8 标志、
 *                        u8 总线（bit0 = CAN0、bit1 = CAN1 最近 1 s 有应答）
 *   1101 命令（订阅）    u8 目标节点（0xFF = 全部）
 *                        只有目标字节     → LED 回到自动模式（显示节点 ID）
 *                        + u8 LED 位图    → LED1~8 按位图亮灭（1 = 亮）
 *                        + u16 DAC        → PA4 输出 0~4095
 *   430  GetInfo（服务） 名称 org.claude.gd32c113.io，unique_id = 芯片 UID，software_image_crc = 镜像 CRC32
 *   435  ExecuteCommand（服务）BEGIN_SOFTWARE_UPDATE（65533，参数 = 文件路径）：应答后把请求交给 bootloader 并复位，
 *                        bootloader 用 uavcan.file.Read 向请求方（文件服务器）读取新固件；RESTART（65535）：复位
 * 消息按 DSDL 手工序列化（小端）。
 */
#include "app.h"
#include "gd32c11x.h"
#include "board.h"
#include "bsp_can.h"
#include "systick.h"

#include "boot_shared.h"
#include "cyio.h"
#include "canard.h"
#include "o1heap.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

#define PEER_TIMEOUT_MS   3000U
#define MAX_PENDING_INFO  4U
#define CAN_LED_US        20000U
#define IFACES            0x03U     /* 接口位图：CAN0 | CAN1 */

static uint8_t heap_arena[8U * 1024U] __attribute__((aligned(O1HEAP_ALIGNMENT)));
static O1HeapInstance *heap;
static canard_t canard;

static canard_subscription_t sub_heartbeat;
static canard_subscription_t sub_command;
static canard_subscription_t sub_get_info;
static canard_subscription_t sub_exec;

/* ExecuteCommand：回调里记下，主循环里应答、执行 */
static struct
{
    uint8_t pending, client, tid, status;
    uint16_t command;
    uint8_t path_len;
    char path[BOOT_PATH_MAX];
} exec_req;
static uint64_t reset_at;   /* 非 0：到时间复位（应答先发出去） */

static uint8_t cyio_vendor_command(uint16_t cmd, const uint8_t *param, uint8_t len);

static uint8_t tid_heartbeat;
static uint8_t tid_status;
static uint32_t peer_seen_ms[CANARD_NODE_ID_CAPACITY];   /* 0 = 没见过 */
static uint64_t can_activity_us;

static struct
{
    uint8_t client;
    uint8_t transfer_id;
} pending_info[MAX_PENDING_INFO];
static uint8_t pending_info_count;

/* ---------------------------------------------------------------- 平台 */

static void *mem_alloc(canard_mem_t mem, size_t size)
{
    (void)mem;
    return o1heapAllocate(heap, size);
}

static void mem_free(canard_mem_t mem, size_t size, void *ptr)
{
    (void)mem;
    (void)size;
    o1heapFree(heap, ptr);
}

static const canard_mem_vtable_t mem_vtable = {mem_free, mem_alloc};

static canard_us_t cb_now(const canard_t *self)
{
    (void)self;
    return (canard_us_t)micros64();
}

static bool cb_tx(canard_t *self, void *user_context, canard_us_t deadline, uint_least8_t iface_index, bool fd,
                  uint32_t extended_can_id, canard_bytes_t can_data)
{
    (void)self;
    (void)user_context;
    (void)deadline;
    (void)fd;
    if (can_data.size > 8U)
        return true;   /* 经典 CAN 不会出现；丢掉，免得无限重试 */
    if (!bsp_can_send(iface_index, extended_can_id, (const uint8_t *)can_data.data, (uint8_t)can_data.size))
    {
        /* 邮箱满。这一路 1 s 内没有任何应答（没接或没有别的节点）：当作已发，直接丢掉。
         * 两路共用一个发送队列，一帧要两路都发完才出队；不这样做，没接的那一路会把另一路也堵住 */
        if (!bsp_can_alive(iface_index, micros64()))
            return true;
        return false;  /* 邮箱满：下次 poll 再发 */
    }
    can_activity_us = micros64();
    return true;
}

static const canard_vtable_t canard_vtable = {cb_now, cb_tx, NULL};

static void free_payload(canard_payload_t payload)
{
    if (payload.origin.data != NULL)
    {
        canard_mem_t m;
        m.vtable = &mem_vtable;
        m.context = NULL;
        mem_free(m, payload.origin.size, payload.origin.data);
    }
}

/* ---------------------------------------------------------------- 时间同步（从站）
 * uavcan.time.Synchronization.1.0（主题 7168），CyIO 控制器是主站，1 s 一次，两步法见 cyio.h：
 *   控制器时间 = 本地 micros64() + offset。io_task 按控制器时间决定 LED 闪烁的相位，所有卡件因而同步闪烁。
 * offset 两个任务都要用（64 位，M3 上不是原子读写）：在临界区里读写。 */
static canard_subscription_t sub_time;
static struct
{
    uint8_t have_prev;          /* 记下了上一条的到达时刻 */
    uint8_t prev_src, prev_tid;
    uint64_t prev_rx_us;        /* 上一条到达的本地时刻（CAN 接收中断里记的） */
    uint8_t valid;              /* 算出过偏差 */
    int64_t offset_us;
    uint64_t updated_us;        /* 最近一次更新偏差的本地时刻 */
    int32_t last_corr_us;       /* 最近一次测得的偏差与估计值之差（诊断：本卡件与控制器对齐的程度，主题 1100 里发出） */
} tsync;

/* 偏差一次变化超过 10 ms（第一次、控制器重启）直接跳到新值；否则每次修正一半，滤掉单次的发送 / 中断抖动 */
#define TSYNC_STEP_US 10000

static int tsync_ok(uint64_t now)
{
    return tsync.valid && (now - tsync.updated_us) < CYIO_TIME_MAX_GAP_US;
}

static void on_time(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                    uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    uint64_t master_prev;
    const uint64_t rx = (uint64_t)timestamp;
    (void)self;
    (void)priority;
    if (cyio_decode_time((const uint8_t *)payload.view.data, payload.view.size, &master_prev) == 0)
    {
        /* 本条带的是上一条的发送时刻：同一主站、传输 ID 紧接着、间隔不太长，才能和上一条的到达时刻配对 */
        if (master_prev != 0U && tsync.have_prev && source_node_id == tsync.prev_src
            && transfer_id == (uint8_t)((tsync.prev_tid + 1U) & 31U) && (rx - tsync.prev_rx_us) < CYIO_TIME_MAX_GAP_US)
        {
            const int64_t off = (int64_t)master_prev - (int64_t)tsync.prev_rx_us;
            const int64_t corr = off - tsync.offset_us;
            const uint8_t jump = (uint8_t)(!tsync.valid || corr > TSYNC_STEP_US || corr < -TSYNC_STEP_US);
            taskENTER_CRITICAL();
            tsync.offset_us = jump ? off : tsync.offset_us + corr / 2;
            tsync.valid = 1U;
            tsync.updated_us = rx;
            taskEXIT_CRITICAL();
            tsync.last_corr_us = jump ? 0 : (int32_t)corr;
        }
        tsync.have_prev = 1U;
        tsync.prev_src = (uint8_t)source_node_id;
        tsync.prev_tid = (uint8_t)transfer_id;
        tsync.prev_rx_us = rx;
    }
    free_payload(payload);
}

static const canard_subscription_vtable_t vt_time = {on_time};

int app_controller_time_ms(uint32_t *ms)
{
    const uint64_t now = micros64();
    int64_t off;
    uint64_t upd;
    uint8_t valid;
    taskENTER_CRITICAL();
    off = tsync.offset_us;
    upd = tsync.updated_us;
    valid = tsync.valid;
    taskEXIT_CRITICAL();
    if (!valid || (now - upd) >= CYIO_TIME_MAX_GAP_US)
        return 0;
    *ms = (uint32_t)((uint64_t)((int64_t)now + off) / 1000U);
    return 1;
}

/* ---------------------------------------------------------------- 订阅 */

static void on_heartbeat(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                         uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    (void)self;
    (void)priority;
    (void)transfer_id;
    if (source_node_id < CANARD_NODE_ID_CAPACITY)
        peer_seen_ms[source_node_id] = (uint32_t)((uint64_t)timestamp / 1000U) | 1U;
    free_payload(payload);
}

static void on_command(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                       uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    const uint8_t *p = (const uint8_t *)payload.view.data;
    const size_t n = payload.view.size;
    (void)self;
    (void)timestamp;
    (void)priority;
    (void)source_node_id;
    (void)transfer_id;
    if (n >= 1U && (p[0] == 0xFFU || p[0] == canard.node_id))
    {
        if (n == 1U)
            g_app.led_cmd = LED_AUTO;
        else
            g_app.led_cmd = p[1];
        if (n >= 4U)
            g_app.dac = (uint16_t)(p[2] | (p[3] << 8));
    }
    free_payload(payload);
}

static void on_get_info(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                        uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    (void)self;
    (void)timestamp;
    (void)priority;
    /* 回调里不能再调库函数：记下来，在主循环里应答 */
    if (pending_info_count < MAX_PENDING_INFO)
    {
        pending_info[pending_info_count].client = source_node_id;
        pending_info[pending_info_count].transfer_id = transfer_id;
        pending_info_count++;
    }
    free_payload(payload);
}

static const canard_subscription_vtable_t vt_heartbeat = {on_heartbeat};
static const canard_subscription_vtable_t vt_command = {on_command};
static const canard_subscription_vtable_t vt_get_info = {on_get_info};

static void on_exec(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                    uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    const uint8_t *p = (const uint8_t *)payload.view.data;
    const size_t n = payload.view.size;
    (void)self;
    (void)timestamp;
    (void)priority;
    /* uavcan.node.ExecuteCommand.1.1 请求：uint16 command，uint8[<=255] parameter */
    if (!exec_req.pending && n >= 3U)
    {
        const uint16_t cmd = (uint16_t)(p[0] | (p[1] << 8));
        const uint8_t plen = p[2];
        exec_req.client = source_node_id;
        exec_req.tid = transfer_id;
        exec_req.command = cmd;
        if (cmd == BOOT_CMD_BEGIN_UPDATE)
        {
            if (plen == 0U || plen > BOOT_PATH_MAX || n < 3U + plen)
            {
                exec_req.status = BOOT_CMD_STATUS_BAD_PARAMETER;
            }
            else
            {
                exec_req.path_len = plen;
                memcpy(exec_req.path, &p[3], plen);
                exec_req.status = BOOT_CMD_STATUS_SUCCESS;
            }
        }
        else if (cmd == BOOT_CMD_RESTART)
        {
            exec_req.status = BOOT_CMD_STATUS_SUCCESS;
        }
        else
        {
            /* CyIO 厂商命令（IDENTIFY、CLEAR_FAULTS、SET_GROUPS、SET_SAFE_MODE）只改状态，回调里直接执行 */
            exec_req.status = cyio_vendor_command(cmd, &p[3], (n >= 3U + plen) ? plen : 0U);
        }
        exec_req.pending = 1U;
    }
    free_payload(payload);
}

static const canard_subscription_vtable_t vt_exec = {on_exec};

/* 把升级请求写进交接区（RAM 末尾 256 字节，复位后保留），bootloader 启动时读取 */
static void write_handoff(void)
{
    boot_handoff_t h;
    memset(&h, 0, sizeof(h));
    h.magic = BOOT_HANDOFF_MAGIC;
    h.node_id = canard.node_id;
    h.server_node_id = exec_req.client;
    h.path_len = exec_req.path_len;
    memcpy(h.path, exec_req.path, exec_req.path_len);
    h.check = boot_crc32(0U, (const uint8_t *)&h, (uint32_t)((const uint8_t *)&h.check - (const uint8_t *)&h));
    memcpy((void *)BOOT_HANDOFF, &h, sizeof(h));
}

/* ---------------------------------------------------------------- 发布 */

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static canard_bytes_chain_t chain(const void *data, size_t size)
{
    canard_bytes_chain_t c;
    c.bytes.size = size;
    c.bytes.data = data;
    c.next = NULL;
    return c;
}

static uint8_t peers_online(uint64_t now)
{
    const uint32_t now_ms = (uint32_t)(now / 1000U);
    uint8_t n = 0U;
    uint32_t i;
    for (i = 0U; i < CANARD_NODE_ID_CAPACITY; i++)
    {
        if (i != canard.node_id && peer_seen_ms[i] != 0U && (uint32_t)(now_ms - peer_seen_ms[i]) < PEER_TIMEOUT_MS)
            n++;
    }
    return n;
}

/* uavcan.node.Heartbeat.1.0：u32 uptime，u8 health（低 2 位），u8 mode（低 3 位），u8 厂商状态 */
static void publish_heartbeat(uint64_t now)
{
    uint8_t buf[7];
    const uint8_t ok = APP_F_EEPROM_OK | APP_F_9555_OK;
    put_u32(buf, (uint32_t)(now / 1000000U));
    buf[4] = ((g_app.flags & ok) == ok) ? 0U : 1U;   /* NOMINAL / ADVISORY */
    buf[5] = 0U;                                        /* OPERATIONAL */
    buf[6] = peers_online(now);
    (void)canard_publish_13b(&canard, (canard_us_t)(now + 1000000U), IFACES, canard_prio_nominal, SUBJECT_HEARTBEAT,
                             tid_heartbeat++, chain(buf, sizeof(buf)), NULL);
}

static void publish_status(uint64_t now)
{
    uint8_t buf[15];
    const int32_t corr = tsync.last_corr_us;
    put_u16(&buf[0], g_app.adc);
    put_u16(&buf[2], g_app.dac);
    buf[4] = g_app.leds;
    buf[5] = g_app.inputs;
    put_u32(&buf[6], g_app.boot_count);
    buf[10] = g_app.flags;
    buf[11] = (uint8_t)((bsp_can_alive(0U, now) ? 1U : 0U) | (bsp_can_alive(1U, now) ? 2U : 0U));
    /* 1.5 起：时间同步诊断——最近一次校正量（µs，截到 ±32767）、bit0 已对时 */
    put_u16(&buf[12], (uint16_t)(int16_t)(corr > 32767 ? 32767 : (corr < -32767 ? -32767 : corr)));
    buf[14] = tsync_ok(now) ? 1U : 0U;
    (void)canard_publish_13b(&canard, (canard_us_t)(now + 100000U), IFACES, canard_prio_nominal, SUBJECT_STATUS,
                             tid_status++, chain(buf, sizeof(buf)), NULL);
}

/* uavcan.node.GetInfo.1.0 应答 */
static void respond_get_info(uint64_t now, uint8_t client, uint8_t transfer_id)
{
    static const char name[] = APP_NODE_NAME;
    uint8_t buf[2 + 2 + 2 + 8 + 16 + 1 + sizeof(name) + 1 + 8 + 1];
    size_t n = 0U;

    buf[n++] = 1U;                                    /* protocol_version 1.0 */
    buf[n++] = 0U;
    buf[n++] = (uint8_t)(APP_HW_VERSION >> 8);        /* hardware_version */
    buf[n++] = (uint8_t)APP_HW_VERSION;
    buf[n++] = APP_SW_MAJOR;                          /* software_version */
    buf[n++] = APP_SW_MINOR;
    memset(&buf[n], 0, 8);                            /* software_vcs_revision_id */
    n += 8U;
    memset(&buf[n], 0, 16);                           /* unique_id：96 位芯片 UID */
    board_uid(&buf[n]);
    n += 16U;
    buf[n++] = (uint8_t)(sizeof(name) - 1U);
    memcpy(&buf[n], name, sizeof(name) - 1U);
    n += sizeof(name) - 1U;
    {
        /* software_image_crc（uint64[<=1]）：通过 bootloader 升级过的镜像才有 */
        const boot_meta_t *m = (const boot_meta_t *)BOOT_META_ADDR;
        if (m->state == BOOT_META_VALID && m->state_check == ~BOOT_META_VALID)
        {
            buf[n++] = 1U;
            buf[n++] = (uint8_t)m->crc32;
            buf[n++] = (uint8_t)(m->crc32 >> 8);
            buf[n++] = (uint8_t)(m->crc32 >> 16);
            buf[n++] = (uint8_t)(m->crc32 >> 24);
            memset(&buf[n], 0, 4);
            n += 4U;
        }
        else
        {
            buf[n++] = 0U;
        }
    }
    buf[n++] = 0U;                                    /* certificate_of_authenticity：无 */
    (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal, SERVICE_GET_INFO, client,
                         transfer_id, chain(buf, n), NULL);
}

/* ---------------------------------------------------------------- CyIO 卡件（见 cyio.h） */

static canard_subscription_t sub_sync, sub_group, sub_output, sub_describe, sub_read;

static struct
{
    uint8_t seen;               /* 收到过 Sync */
    uint8_t mode;
    uint16_t cycle;
    uint16_t period_ms;
    uint64_t last_sync_us;
    uint8_t forced_safe;        /* 组播 SAFE：直到 CLEAR_FAULTS */
    uint8_t have_out;
    uint8_t dout;
    int16_t ao;
    uint8_t sync_lost;
    uint16_t sync_losses;
    uint8_t latch;              /* 收到 Sync / LATCH：采样并发布 Input */
    uint32_t groups;
    uint8_t out_node;           /* Output 订阅对应的节点 ID */
    uint8_t read_pending, read_client, read_tid, read_what;
    uint8_t desc_pending, desc_client, desc_tid;
    uint8_t tid_input, tid_diag;
    uint64_t next_input_us, next_diag_us;
    uint8_t last_diag_state;
    uint16_t last_diag_error;
    uint16_t min_timeout_ms;    /* Sync 超时下限（SET_SYNC_TIMEOUT） */
    uint8_t ctrl_version;       /* 控制器的协议版本（Sync 第 6 字节） */
    uint8_t bad_version;        /* 控制器版本低于 CYIO_VERSION_MIN：不执行它的 Sync，Diag 报配置问题 */
} cy;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount();
}

static uint16_t sync_timeout_ms(void)
{
    const uint32_t t = 3U * cy.period_ms;
    return (uint16_t)(t < cy.min_timeout_ms ? cy.min_timeout_ms : (t > 60000U ? 60000U : t));
}

static uint8_t cyio_vendor_command(uint16_t cmd, const uint8_t *param, uint8_t len)
{
    switch (cmd)
    {
    case CYIO_CMD_IDENTIFY:
        g_app.identify_until_ms = now_ms() + 3000U;
        return BOOT_CMD_STATUS_SUCCESS;
    case CYIO_CMD_CLEAR_FAULTS:
        cy.forced_safe = 0U;
        cy.sync_losses = 0U;
        return BOOT_CMD_STATUS_SUCCESS;
    case CYIO_CMD_SET_GROUPS:
        if (len < 4U)
            return BOOT_CMD_STATUS_BAD_PARAMETER;
        cy.groups = cyio_get32(param);
        return BOOT_CMD_STATUS_SUCCESS;
    case CYIO_CMD_SET_SYNC_TIMEOUT:
        if (len < 2U || cyio_get16(param) < 50U || cyio_get16(param) > 10000U)
            return BOOT_CMD_STATUS_BAD_PARAMETER;
        cy.min_timeout_ms = cyio_get16(param);
        return BOOT_CMD_STATUS_SUCCESS;
    case CYIO_CMD_SET_SAFE_MODE:
        if (len < 1U || param[0] > 1U)
            return BOOT_CMD_STATUS_BAD_PARAMETER;
        g_app.safe_hold = param[0];
        return BOOT_CMD_STATUS_SUCCESS;
    default:
        return BOOT_CMD_STATUS_BAD_COMMAND;
    }
}

static void on_sync(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                    uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    cyio_sync_t s;
    (void)self;
    (void)priority;
    (void)source_node_id;
    (void)transfer_id;
    if (cyio_decode_sync((const uint8_t *)payload.view.data, payload.view.size, &s) == 0)
    {
        cy.ctrl_version = s.version;
        cy.bad_version = (uint8_t)!cyio_version_ok(s.version);
        if (cy.bad_version)
        {
            free_payload(payload);   /* 不兼容的控制器：不当作 Sync（输出按 Sync 超时进入安全状态） */
            return;
        }
        cy.seen = 1U;
        cy.mode = s.mode;
        cy.cycle = s.cycle;
        cy.period_ms = s.period_ms;
        cy.last_sync_us = (uint64_t)timestamp;
        cy.latch = 1U;   /* 同步采样：每个 Sync 发布一次 Input */
    }
    free_payload(payload);
}

static void on_group(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                     uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    cyio_group_t g;
    (void)self;
    (void)timestamp;
    (void)priority;
    (void)source_node_id;
    (void)transfer_id;
    if (cyio_decode_group((const uint8_t *)payload.view.data, payload.view.size, &g) == 0 && (g.groups & cy.groups) != 0U)
    {
        switch (g.command)
        {
        case CYIO_GROUP_IDENTIFY:
            g_app.identify_until_ms = now_ms() + (g.arg ? g.arg : 3000U);
            break;
        case CYIO_GROUP_SAFE:
            cy.forced_safe = 1U;
            break;
        case CYIO_GROUP_LATCH:
            cy.latch = 1U;
            break;
        case CYIO_GROUP_CLEAR_FAULTS:
            cy.forced_safe = 0U;
            cy.sync_losses = 0U;
            break;
        case CYIO_GROUP_LAMP_TEST:
            g_app.lamp_until_ms = now_ms() + (g.arg ? g.arg : 2000U);
            break;
        default:
            break;
        }
    }
    free_payload(payload);
}

static void on_output(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                      uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    static cyio_process_t o;
    (void)self;
    (void)timestamp;
    (void)priority;
    (void)source_node_id;
    (void)transfer_id;
    if (cyio_decode_output((const uint8_t *)payload.view.data, payload.view.size, &o) == 0 && (o.flags & 1U))
    {
        cy.dout = o.n_do ? o.dout[0] : 0U;
        cy.ao = o.n_ao ? o.ao[0] : 0;
        cy.have_out = 1U;
    }
    free_payload(payload);
}

static void on_describe(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                        uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    (void)self;
    (void)timestamp;
    (void)priority;
    cy.desc_client = source_node_id;
    cy.desc_tid = transfer_id;
    cy.desc_pending = 1U;
    free_payload(payload);
}

static void on_read(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                    uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
    (void)self;
    (void)timestamp;
    (void)priority;
    cy.read_client = source_node_id;
    cy.read_tid = transfer_id;
    cy.read_what = payload.view.size >= 1U ? ((const uint8_t *)payload.view.data)[0] : CYIO_READ_INPUT;
    cy.read_pending = 1U;
    free_payload(payload);
}

static const canard_subscription_vtable_t vt_sync = {on_sync};
static const canard_subscription_vtable_t vt_group = {on_group};
static const canard_subscription_vtable_t vt_output = {on_output};
static const canard_subscription_vtable_t vt_describe = {on_describe};
static const canard_subscription_vtable_t vt_read = {on_read};

/* Output 的主题跟节点 ID 走：ID 变了（冲突迁移）要重新订阅 */
static void cyio_subscribe_output(void)
{
    if (cy.out_node == canard.node_id)
        return;
    if (cy.out_node != 0U)
        canard_unsubscribe(&canard, &sub_output);
    (void)canard_subscribe_13b(&canard, &sub_output, (uint16_t)(CYIO_SUBJECT_OUTPUT + canard.node_id), 32U,
                               CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_output);
    cy.out_node = canard.node_id;
}

static void cyio_init(void)
{
    cy.groups = 1U;   /* 默认属于组 0 */
    cy.min_timeout_ms = CYIO_DEFAULT_MIN_TIMEOUT;
    (void)canard_subscribe_13b(&canard, &sub_sync, CYIO_SUBJECT_SYNC, 16U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                               &vt_sync);
    (void)canard_subscribe_13b(&canard, &sub_group, CYIO_SUBJECT_GROUP, 16U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                               &vt_group);
    (void)canard_subscribe_13b(&canard, &sub_time, CYIO_SUBJECT_TIME, CYIO_TIME_SIZE, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                               &vt_time);
    (void)canard_subscribe_request(&canard, &sub_describe, CYIO_SERVICE_DESCRIBE, 0U,
                                   CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_describe);
    (void)canard_subscribe_request(&canard, &sub_read, CYIO_SERVICE_READ, 4U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                                   &vt_read);
    cyio_subscribe_output();
}

static void cyio_build_input(cyio_process_t *in)
{
    const uint8_t inputs = g_app.inputs;
    const uint8_t mod_fault = (g_app.flags & APP_F_9555_OK) ? 0U : 1U;
    memset(in, 0, sizeof(*in));
    in->cycle = cy.cycle;
    in->flags = (uint8_t)((g_app.ctrl == CTRL_ACTIVE ? CYIO_IN_ACTIVE : 0U) | (g_app.ctrl == CTRL_SAFE ? CYIO_IN_SAFE : 0U)
                          | (mod_fault ? (CYIO_IN_MODULE_FAULT | CYIO_IN_CHANNEL_FAULT) : 0U)
                          | (cy.sync_lost ? CYIO_IN_SYNC_LOST : 0U) | (tsync_ok(micros64()) ? CYIO_IN_TIME_SYNCED : 0U));
    in->n_di = CARD_N_DI;
    in->din[0] = mod_fault ? 0U : (uint8_t)~inputs;   /* 插跳线 = 1 */
    in->n_ai = CARD_N_AI;
    in->ai[0] = (int16_t)((uint32_t)g_app.adc * 32000U / 4095U);
    in->n_do = CARD_N_DO;
    in->dout[0] = g_app.leds;
    in->n_ao = CARD_N_AO;
    in->ao[0] = g_app.ao_applied;
}

static void cyio_build_diag(cyio_diag_t *d)
{
    const uint8_t mod_fault = (g_app.flags & APP_F_9555_OK) ? 0U : 1U;
    bsp_can_stats_t st;
    unsigned i;
    memset(d, 0, sizeof(*d));
    d->n_ch = CARD_N_DI + CARD_N_DO + CARD_N_AI + CARD_N_AO;
    if (mod_fault)   /* 9555 不通：DI、DO 通道全部故障 */
        for (i = 0; i < CARD_N_DI + CARD_N_DO; i++)
            cyio_set_bit(d->ch_fault, i, 1);
    d->state = (uint8_t)((mod_fault ? (CYIO_DIAG_MODULE_FAULT | CYIO_DIAG_CHANNEL_FAULT) : CYIO_DIAG_OK)
                         | (((g_app.flags & APP_F_EEPROM_WP) || cy.bad_version) ? CYIO_DIAG_CONFIG : 0U)
                         | (g_app.ctrl == CTRL_SAFE ? CYIO_DIAG_SAFE : 0U) | (cy.sync_lost ? CYIO_DIAG_SYNC_LOST : 0U));
    /* 错误码：1 9555 不通，2 EEPROM 写保护，3 控制器协议版本不兼容 */
    d->error = (uint16_t)(mod_fault ? 1U : (cy.bad_version ? 3U : ((g_app.flags & APP_F_EEPROM_WP) ? 2U : 0U)));
    d->sync_losses = cy.sync_losses;
    bsp_can_stats(1U, &st);
    d->can_errors = (uint16_t)(st.tec + st.rec);
}

static void cyio_poll(uint64_t now)
{
    uint8_t buf[64];
    size_t n;
    uint8_t sync_ok, active;
    cyio_subscribe_output();

    /* 输出由谁决定 */
    sync_ok = cy.seen && (now < cy.last_sync_us || (now - cy.last_sync_us) < (uint64_t)sync_timeout_ms() * 1000U);
    if (cy.seen && !sync_ok && !cy.sync_lost)
    {
        cy.sync_lost = 1U;
        cy.sync_losses++;
    }
    if (sync_ok)
        cy.sync_lost = 0U;
    active = sync_ok && cy.mode == CYIO_MODE_RUN && !cy.forced_safe && cy.have_out;
    g_app.do_out = cy.dout;
    g_app.ao_out = cy.ao;
    g_app.ctrl = !cy.seen ? CTRL_NONE : (active ? CTRL_ACTIVE : CTRL_SAFE);
    if (!active)
        cy.have_out = 0U;   /* 重新进入 RUN 时，等收到新的 Output 再执行 */

    /* Input：每个 Sync（同步采样）；没有 Sync 时每 100 ms */
    if (cy.latch || (!sync_ok && now >= cy.next_input_us))
    {
        static cyio_process_t in;
        cy.latch = 0U;
        cy.next_input_us = now + 100000U;
        cyio_build_input(&in);
        n = cyio_encode_input(&in, buf);
        (void)canard_publish_13b(&canard, (canard_us_t)(now + 50000U), IFACES, canard_prio_high,
                                 (uint16_t)(CYIO_SUBJECT_INPUT + canard.node_id), cy.tid_input++, chain(buf, n), NULL);
    }

    /* Diag：1 s 一次，状态 / 错误码变化时立即 */
    {
        static cyio_diag_t d;
        cyio_build_diag(&d);
        if (now >= cy.next_diag_us || d.state != cy.last_diag_state || d.error != cy.last_diag_error)
        {
            cy.next_diag_us = now + 1000000U;
            cy.last_diag_state = d.state;
            cy.last_diag_error = d.error;
            n = cyio_encode_diag(&d, buf);
            (void)canard_publish_13b(&canard, (canard_us_t)(now + 500000U), IFACES, canard_prio_nominal,
                                     (uint16_t)(CYIO_SUBJECT_DIAG + canard.node_id), cy.tid_diag++, chain(buf, n), NULL);
        }
    }

    if (cy.desc_pending)
    {
        cyio_describe_t d;
        memset(&d, 0, sizeof(d));
        strcpy(d.model, CYIO_CARD_MODEL);
        d.n_di = CARD_N_DI;
        d.n_do = CARD_N_DO;
        d.n_ai = CARD_N_AI;
        d.n_ao = CARD_N_AO;
        d.groups = cy.groups;
        d.safe_hold = g_app.safe_hold;
        d.timeout_ms = sync_timeout_ms();
        n = cyio_encode_describe(&d, buf);
        (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal, CYIO_SERVICE_DESCRIBE,
                             cy.desc_client, cy.desc_tid, chain(buf, n), NULL);
        cy.desc_pending = 0U;
    }
    if (cy.read_pending)
    {
        if (cy.read_what == CYIO_READ_DIAG)
        {
            static cyio_diag_t d;
            cyio_build_diag(&d);
            n = cyio_encode_diag(&d, buf);
        }
        else
        {
            static cyio_process_t in;
            cyio_build_input(&in);
            n = cyio_encode_input(&in, buf);
        }
        (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal, CYIO_SERVICE_READ,
                             cy.read_client, cy.read_tid, chain(buf, n), NULL);
        cy.read_pending = 0U;
    }
}

/* ---------------------------------------------------------------- 任务 */

static void node_init(void)
{
    canard_mem_t mem;
    canard_mem_set_t mem_set;
    uint8_t uid[12];
    uint64_t seed;

    mem.vtable = &mem_vtable;
    mem.context = NULL;
    mem_set.tx_transfer = mem;
    mem_set.tx_frame = mem;
    mem_set.rx_session = mem;
    mem_set.rx_payload = mem;
    mem_set.rx_filters = mem;

    board_uid(uid);
    memcpy(&seed, uid, 8);
    seed ^= (uint64_t)(uid[8] | (uid[9] << 8) | (uid[10] << 16) | ((uint32_t)uid[11] << 24)) << 17;

    heap = o1heapInit(heap_arena, sizeof(heap_arena));
    (void)canard_new(&canard, &canard_vtable, mem_set, IFACES, 32U, seed, 0U);
    canard.tx.fd = false;   /* 经典 CAN */
    /* 跳线或 EEPROM 给了 ID 就用它；io_task 在 UID 兜底时也给了一个，统一设进去。
     * 协议栈仍会监测冲突：总线上有别的节点用同一个 ID，它会自动换到空闲 ID（下面会存进 EEPROM） */
    (void)canard_set_node_id(&canard, g_app.node_id);

    (void)canard_subscribe_13b(&canard, &sub_heartbeat, SUBJECT_HEARTBEAT, 7U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                               &vt_heartbeat);
    (void)canard_subscribe_13b(&canard, &sub_command, SUBJECT_COMMAND, 8U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                               &vt_command);
    (void)canard_subscribe_request(&canard, &sub_get_info, SERVICE_GET_INFO, 0U,
                                   CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_get_info);
    (void)canard_subscribe_request(&canard, &sub_exec, BOOT_SVC_EXECUTE_COMMAND, 300U,
                                   CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_exec);
    cyio_init();
}

/* 可以发送的接口：有空邮箱，或者这一路没接（发送时直接丢弃，见 cb_tx） */
static uint_least8_t tx_ready(uint64_t now)
{
    uint_least8_t bits = 0U;
    uint8_t i;
    for (i = 0U; i < 2U; i++)
    {
        if (bsp_can_tx_free(i) || !bsp_can_alive(i, now))
            bits |= (uint_least8_t)(1U << i);
    }
    return bits;
}

void cyphal_task(void *arg)
{
    uint64_t next_heartbeat = 0U, next_status = 0U;
    uint8_t known_id;
    (void)arg;

    while (!g_app.io_ready)
        vTaskDelay(pdMS_TO_TICKS(5));
    bsp_can_init();
    node_init();
    known_id = canard.node_id;
    printf("[cyphal] node-ID %u, CAN0 + CAN1 1 Mbit/s\r\n", known_id);

    for (;;)
    {
        bsp_can_frame_t f;
        uint64_t now = micros64();

        while (bsp_can_recv(&f))
        {
            canard_bytes_t data;
            can_activity_us = now;
            if (!f.ext || f.rtr)
                continue;   /* Cyphal 只用扩展数据帧 */
            data.size = f.len;
            data.data = f.data;
            /* 用中断里记下的到达时刻（不是这里的轮询时刻）：时间同步、传输超时都更准 */
            (void)canard_ingest_frame(&canard, (canard_us_t)f.ts_us, f.iface, f.id, data);
        }

        /* 协议栈因冲突换了 ID：记下来并存进 EEPROM（跳线给的 ID 不存，只报冲突） */
        if (canard.node_id != known_id)
        {
            known_id = canard.node_id;
            g_app.node_id = known_id;
            if (g_app.flags & APP_F_ID_JUMPER)
                g_app.flags |= APP_F_ID_CONFLICT;
            else
                g_app.save_node_id = known_id;
            printf("[cyphal] node-ID collision, moved to %u\r\n", known_id);
        }

        if (now >= next_heartbeat)
        {
            next_heartbeat = now + 1000000U;
            publish_heartbeat(now);
        }
        if (now >= next_status)
        {
            next_status = now + 100000U;
            publish_status(now);
        }
        while (pending_info_count > 0U)
        {
            pending_info_count--;
            respond_get_info(now, pending_info[pending_info_count].client, pending_info[pending_info_count].transfer_id);
        }
        if (exec_req.pending)
        {
            const uint8_t st = exec_req.status;
            (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal,
                                 BOOT_SVC_EXECUTE_COMMAND, exec_req.client, exec_req.tid, chain(&st, 1U), NULL);
            if (st == BOOT_CMD_STATUS_SUCCESS)
            {
                if (exec_req.command == BOOT_CMD_BEGIN_UPDATE)
                {
                    write_handoff();
                    printf("[cyphal] software update from node %u: %.*s\r\n", exec_req.client, exec_req.path_len,
                           exec_req.path);
                }
                reset_at = now + 200000U;
            }
            exec_req.pending = 0U;
        }
        if (reset_at != 0U && now >= reset_at)
            NVIC_SystemReset();

        cyio_poll(now);
        bsp_can_poll(now);
        canard_poll(&canard, tx_ready(now));

        board_led_can((now - can_activity_us) < CAN_LED_US);
        vTaskDelay(1);
    }
}
