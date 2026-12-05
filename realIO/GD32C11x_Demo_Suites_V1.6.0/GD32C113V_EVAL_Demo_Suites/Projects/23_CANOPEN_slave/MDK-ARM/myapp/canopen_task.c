/*
 * CANopen 任务（CANopenNode v4，经典 CAN 1 Mbit/s，CAN0 + CAN1 双路）：
 *   - 上电等待 io_task 读完跳线/EEPROM 确定节点 ID（1..127）
 *   - NMT / 心跳（0x700+ID，1 s），上电直接进入 OPERATIONAL
 *   - SDO 服务器（0x600+ID / 0x580+ID），EMCY（0x80+ID），SYNC（0x80）
 *   - TPDO1（0x180+ID，100 ms）：DI、DO 回读、ADC、DAC 回读、状态标志、CAN 活跃掩码
 *   - RPDO1（0x200+ID）：控制 LED1~8（DO）、DAC（AO）与 LED 模式
 *   - CiA 302-3 OTA（0x1F51:01 = 0x00/0x80 进入 bootloader，0x02 复位）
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

#include <stdio.h>
#include <string.h>

#define FIRST_HB_TIME_MS   500U
#define SDO_SRV_TIMEOUT_MS 1000U
#define CAN_LED_US         20000U

static CO_t *s_co;
static uint8_t s_node_id;
static uint64_t s_last_us;
static uint64_t s_can_act_us;
static uint64_t s_reset_at_us;
static uint8_t s_reset_to_bl;
static uint8_t s_last_do_od;
static int16_t s_last_ao_od;
static uint8_t s_last_mode_od;

static OD_extension_t s_ext_1f50;
static OD_extension_t s_ext_1f51;
static OD_extension_t s_ext_6200;

/* ---------------------------------------------------------------- OTA 交接 */

static void write_handoff_enter_bl(void)
{
    boot_handoff_t h;
    memset(&h, 0, sizeof(h));
    h.magic = BOOT_HANDOFF_MAGIC;
    h.node_id = s_node_id;
    h.reason = BOOT_REASON_OTA;
    h.check = boot_crc32(0U, (const uint8_t *)&h, (uint32_t)((const uint8_t *)&h.check - (const uint8_t *)&h));
    memcpy((void *)BOOT_HANDOFF, &h, sizeof(h));
    __DSB();
}

/* App 中不允许直接写 0x1F50:01（必须先进入 Bootloader） */
static ODR_t od_write_1f50(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    (void)stream;
    (void)buf;
    (void)count;
    if (countWritten != NULL)
        *countWritten = 0U;
    return ODR_DATA_DEV_STATE;
}

/* CiA 302-3 Program Control (0x1F51:01) */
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
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
        s_reset_to_bl = 1U;
        s_reset_at_us = micros64() + 200000U;   /* 让 SDO 应答先发出 */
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

/* SDO 写 0x6200:01（DO）时自动切到手动模式，方便直接调试 LED1~8 */
static ODR_t od_write_6200(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    ODR_t r = OD_writeOriginal(stream, buf, count, countWritten);
    if (r == ODR_OK && stream->subIndex == 1U)
    {
        OD_RAM.x2002_ledMode = LED_MODE_MANUAL;
        g_app.led_mode = LED_MODE_MANUAL;
        s_last_mode_od = LED_MODE_MANUAL;
    }
    return r;
}

/* ---------------------------------------------------------------- NMT 状态回调 */

static void on_nmt_change(CO_NMT_internalState_t state)
{
    switch (state)
    {
    case CO_NMT_OPERATIONAL:
        g_app.nmt_led = NMT_LED_OP;
        break;
    case CO_NMT_STOPPED:
        g_app.nmt_led = NMT_LED_STOPPED;
        break;
    case CO_NMT_PRE_OPERATIONAL:
        g_app.nmt_led = NMT_LED_PREOP;
        break;
    default:
        g_app.nmt_led = NMT_LED_INIT;
        break;
    }
}

/* ---------------------------------------------------------------- 协议栈启动 / 重置 */

static void sync_meta_to_od(void)
{
#if FW_RELEASE
    const boot_meta_t *m = (const boot_meta_t *)BOOT_META_ADDR;
    if (m->state == BOOT_META_VALID && m->state_check == ~BOOT_META_VALID)
    {
        OD_RAM.x1F56_programSoftwareId[0] = m->crc32;
        OD_RAM.x2001_boardStatus.appSize = m->size;
    }
    else
    {
        OD_RAM.x1F56_programSoftwareId[0] = 0U;
        OD_RAM.x2001_boardStatus.appSize = 0U;
    }
    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
    OD_RAM.x2001_boardStatus.fwMode = 1U;
#else
    OD_RAM.x1F56_programSoftwareId[0] = 0U;
    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_UNSUPPORTED;
    OD_RAM.x2001_boardStatus.appSize = 0U;
    OD_RAM.x2001_boardStatus.fwMode = 0U;
#endif
}

static void co_start(void)
{
    uint32_t err_info = 0U;
    uint32_t heap_used = 0U;
    uint8_t uid[12];

    if (s_co == NULL)
    {
        s_co = CO_new(NULL, &heap_used);

        /* 身份对象序列号 = 芯片 96-bit UID 的 CRC32 */
        board_uid(uid);
        OD_PERSIST_COMM.x1018_identity.serialNumber = boot_crc32(0U, uid, sizeof(uid));
        sync_meta_to_od();

        /* 挂载 OD 回调 */
        s_ext_1f50.object = NULL;
        s_ext_1f50.read = NULL;
        s_ext_1f50.write = od_write_1f50;
        (void)OD_extension_init(OD_ENTRY_H1F50, &s_ext_1f50);

        s_ext_1f51.object = NULL;
        s_ext_1f51.read = OD_readOriginal;
        s_ext_1f51.write = od_write_1f51;
        (void)OD_extension_init(OD_ENTRY_H1F51, &s_ext_1f51);

        s_ext_6200.object = NULL;
        s_ext_6200.read = OD_readOriginal;
        s_ext_6200.write = od_write_6200;
        (void)OD_extension_init(OD_ENTRY_H6200, &s_ext_6200);
    }

    s_co->CANmodule->CANnormal = false;
    CO_CANsetConfigurationMode(NULL);
    CO_CANmodule_disable(s_co->CANmodule);

    (void)CO_CANinit(s_co, NULL, 1000U);
    (void)CO_CANopenInit(s_co, NULL, NULL, OD, NULL, CO_NMT_STARTUP_TO_OPERATIONAL,
                         FIRST_HB_TIME_MS, SDO_SRV_TIMEOUT_MS, 0U, false, s_node_id, &err_info);
    (void)CO_CANopenInitPDO(s_co, s_co->em, OD, s_node_id, &err_info);
    CO_NMT_initCallbackChanged(s_co->NMT, on_nmt_change);
    CO_CANsetNormalMode(s_co->CANmodule);

    g_app.nmt_led = NMT_LED_OP;
    s_last_do_od = OD_RAM.x6200_writeOutput8Bit[0];
    s_last_ao_od = OD_RAM.x6411_writeAnalogueOutput16Bit[0];
    s_last_mode_od = OD_RAM.x2002_ledMode;
}

/* ---------------------------------------------------------------- 任务主循环 */

void canopen_task(void *arg)
{
    uint8_t last_flags = 0xFFU;
    (void)arg;

    while (!g_app.io_ready)
        vTaskDelay(pdMS_TO_TICKS(5));

    s_node_id = g_app.node_id;
    if (s_node_id == 0U || s_node_id > 127U)
        s_node_id = 0x10U;

    bsp_can_init();
    co_start();
    s_last_us = micros64();
    printf("[canopen] node-ID %u (0x%02X), CAN0 + CAN1 1 Mbit/s, CRC 0x%08lX\r\n",
           s_node_id, s_node_id, (unsigned long)OD_RAM.x1F56_programSoftwareId[0]);

    for (;;)
    {
        bsp_can_frame_t f;
        const uint64_t now = micros64();
        uint32_t dt_us;
        bool_t sync_was = false;
        CO_NMT_reset_cmd_t reset;

        /* 1. 接收 CAN 帧并送入协议栈（仅 11 位标准帧） */
        while (bsp_can_recv(&f))
        {
            s_can_act_us = now;
            if (!f.ext)
            {
                co_driver_receive(s_co->CANmodule, (uint16_t)f.id, f.rtr ? true : false, f.len, f.data);
            }
        }

        /* 2. 同步 IO 状态到对象字典 */
        OD_RAM.x2000_bootCount = g_app.boot_count;
        OD_RAM.x2001_boardStatus.flags = g_app.flags;
        OD_RAM.x2001_boardStatus.busAlive = (uint8_t)((bsp_can_alive(0U, now) ? 1U : 0U)
                                                      | (bsp_can_alive(1U, now) ? 2U : 0U));
        OD_RAM.x6000_readInput8Bit[0] = g_app.di_bits;
        OD_RAM.x6401_readAnalogueInput16Bit[0] = (int16_t)g_app.adc;

        /* 硬件异常变化时通过 EMCY 上报 */
        if (g_app.flags != last_flags)
        {
            last_flags = g_app.flags;
            if ((last_flags & APP_F_9555_OK) == 0U)
                CO_errorReport(s_co->em, CO_EM_GENERIC_ERROR, CO_EMC_HARDWARE, 0x00009555U);
            else
                CO_errorReset(s_co->em, CO_EM_GENERIC_ERROR, 0U);
        }

        /* 3. 协议栈周期推进（微秒步长） */
        dt_us = (uint32_t)(now - s_last_us);
        s_last_us = now;
        if (dt_us > 100000U)
            dt_us = 100000U;

        reset = CO_process(s_co, false, dt_us, NULL);
        if (s_co->nodeIdUnconfigured == false)
        {
            sync_was = (CO_process_SYNC(s_co, dt_us, NULL) == CO_SYNC_RX_TX);
            CO_process_RPDO(s_co, sync_was, dt_us, NULL);
            CO_process_TPDO(s_co, sync_was, dt_us, NULL);
        }

        /* 4. 将 RPDO/SDO 写入的输出命令交给 io_task */
        if (OD_RAM.x2002_ledMode != s_last_mode_od)
        {
            s_last_mode_od = OD_RAM.x2002_ledMode;
            g_app.led_mode = (s_last_mode_od != 0U) ? LED_MODE_AUTO : LED_MODE_MANUAL;
        }
        if (OD_RAM.x6200_writeOutput8Bit[0] != s_last_do_od)
        {
            s_last_do_od = OD_RAM.x6200_writeOutput8Bit[0];
            g_app.do_cmd = s_last_do_od;
        }
        if (OD_RAM.x6411_writeAnalogueOutput16Bit[0] != s_last_ao_od)
        {
            int16_t v = OD_RAM.x6411_writeAnalogueOutput16Bit[0];
            if (v < 0)
                v = 0;
            if (v > 4095)
                v = 4095;
            s_last_ao_od = v;
            OD_RAM.x6411_writeAnalogueOutput16Bit[0] = v;
            g_app.dac_cmd = (uint16_t)v;
        }

        /* 5. NMT 复位处理 */
        if (reset == CO_RESET_COMM)
        {
            printf("[canopen] NMT reset comm\r\n");
            co_start();
        }
        else if (reset == CO_RESET_APP)
        {
            printf("[canopen] NMT reset node -> reboot\r\n");
            s_reset_to_bl = 0U;
            s_reset_at_us = now + 50000U;
        }

        /* 6. 刷新未发出的 CAN 帧与邮箱超时撤销 */
        co_driver_flush(s_co->CANmodule);
        bsp_can_poll(now);

        if (co_driver_last_tx_us() > s_can_act_us)
            s_can_act_us = co_driver_last_tx_us();
        board_led_can((now - s_can_act_us) < CAN_LED_US);

        /* 7. 延时复位（确保 SDO 应答帧先发完） */
        if (s_reset_at_us != 0U && now >= s_reset_at_us)
        {
            if (s_reset_to_bl)
            {
                printf("[canopen] entering bootloader (node-ID %u)\r\n", s_node_id);
                write_handoff_enter_bl();
            }
            NVIC_SystemReset();
        }

        vTaskDelay(1);
    }
}
