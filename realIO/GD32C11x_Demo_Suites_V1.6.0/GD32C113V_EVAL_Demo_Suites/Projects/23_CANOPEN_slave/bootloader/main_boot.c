/*
 * GD32C113 IO 板 CANopen Bootloader（CAN0 + CAN1 经典 CAN 1 Mbit/s，CiA 302-3 SDO 升级）
 * 与 22_cyphal_work/bootloader/main_boot.c 保持一致的 Flash 布局与安全校验策略：
 *
 *   上电：交接区有 OTA 请求          → 停留在 bootloader 等待 SDO 下载
 *         镜像信息页 PENDING / 损坏  → 停留在 bootloader 等待重新下载
 *         否则 app 向量表合理        → 直接跳转到 0x08008000 启动 app
 *
 *   Bootloader 中（心跳 PRE-OPERATIONAL，0x1008 = "GD32C113_CANOPEN_BL"，0x100A = "0.0"）：
 *     0x1F51:01 = 3（Clear）   ：标记 PENDING 并擦除 96 KB app 区
 *     0x1F50:01（Domain 写）   ：支持 SDO 分段与块传输；首块校验向量表通过后（若未擦除则自动擦除）流式写入 Flash
 *     0x1F51:01 = 1（Start）   ：校验整包 CRC32、写 VALID 元数据，200 ms 后复位跳转新 app
 *     0x1F51:01 = 2（Reset）   ：200 ms 后复位
 *     0x1F56:01（读）          ：返回当前镜像 CRC32
 *     0x1F57:01（读）          ：返回 OTA 状态/错误码（CO_OTA_ST_*）
 *
 *   LED9（PB1）：等待时 1 Hz 闪，下载时每 256 B 翻转；LED10（PB2）：CAN 活动指示
 */
#include "gd32c11x.h"
#include "systick.h"
#include "bsp_can.h"
#include "boot_shared.h"

#include "CANopen.h"
#include "OD.h"

#include <string.h>

#define UID_BASE_ADDR       0x1FFFF7E8U
#define FIRST_HB_TIME_MS    200U
#define SDO_SRV_TIMEOUT_MS  2000U
#define CAN_LED_US          20000U

static CO_t *s_co;
static uint8_t s_node_id;
static uint64_t s_reset_at;
static uint64_t s_can_act_us;

static OD_extension_t s_ext_1f50;
static OD_extension_t s_ext_1f51;

/* 下载状态 */
static struct {
    uint8_t  erased;           /* 已标记 PENDING 并擦除 app 区 */
    uint8_t  complete;         /* 一次完整的 0x1F50 下载已完成 */
    uint32_t written;          /* 已写入 Flash 的字节数（4 字节对齐） */
    uint32_t total_size;       /* 已接收的总字节数 */
    uint32_t crc32;            /* 下载完成后的整包 CRC32 */
    uint8_t  tail[4];          /* 未满 4 字节的暂存区 */
    uint8_t  tail_len;
    uint8_t  vec_buf[8];       /* 前 8 字节向量表缓存（擦除前先检验） */
    uint8_t  vec_len;
    uint32_t led_mark;
} s_dl;

/* ---------------------------------------------------------------- 小工具 */

static uint16_t crc16_ccitt(const uint8_t *p, uint32_t n)
{
    uint16_t crc = 0xFFFFU;
    uint32_t i;
    int b;
    for (i = 0U; i < n; i++)
    {
        crc ^= (uint16_t)((uint16_t)p[i] << 8);
        for (b = 0; b < 8; b++)
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
    }
    return crc;
}

static void read_uid(uint8_t out[12])
{
    const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE_ADDR;
    uint32_t i;
    for (i = 0U; i < 3U; i++)
    {
        const uint32_t w = uid[i];
        out[4U * i + 0U] = (uint8_t)w;
        out[4U * i + 1U] = (uint8_t)(w >> 8);
        out[4U * i + 2U] = (uint8_t)(w >> 16);
        out[4U * i + 3U] = (uint8_t)(w >> 24);
    }
}

static void led_run_toggle(void)
{
    GPIO_OCTL(GPIOB) ^= GPIO_PIN_1;
}

/* ---------------------------------------------------------------- 镜像检查与跳转 */

static int vectors_ok(uint32_t sp, uint32_t pc)
{
    return sp > BOOT_RAM_BASE && sp <= BOOT_RAM_APP_END && (sp & 3U) == 0U
        && pc >= BOOT_APP_BASE && pc < BOOT_APP_BASE + BOOT_APP_MAX && (pc & 1U) != 0U;
}

static const boot_meta_t *meta(void)
{
    return (const boot_meta_t *)BOOT_META_ADDR;
}

static int meta_valid(void)
{
    return meta()->state == BOOT_META_VALID && meta()->state_check == ~BOOT_META_VALID
        && meta()->size >= 8U && meta()->size <= BOOT_APP_MAX;
}

static int app_bootable(void)
{
    const uint32_t *v = (const uint32_t *)BOOT_APP_BASE;
    const uint32_t state = meta()->state;
    if (!vectors_ok(v[0], v[1]))
        return 0;
    if (state == BOOT_META_ERASED)
        return 1;                     /* 调试器直接烧的 Release app */
    if (!meta_valid())
        return 0;                     /* PENDING 或半写 */
    return 1;
}

__asm static void boot_jump(uint32_t sp, uint32_t pc)
{
    MSR MSP, r0
    BX r1
}

static void jump_to_app(void)
{
    const uint32_t *v = (const uint32_t *)BOOT_APP_BASE;
    SCB->VTOR = BOOT_APP_BASE;
    boot_jump(v[0], v[1]);
}

/* ---------------------------------------------------------------- Flash 操作 */

static int flash_erase_range(uint32_t addr, uint32_t size)
{
    uint32_t a;
    for (a = addr; a < addr + size; a += BOOT_FLASH_PAGE)
    {
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR | FMC_FLAG_PGAERR);
        if (fmc_page_erase(a) != FMC_READY)
            return -1;
    }
    return 0;
}

static int flash_program_word(uint32_t addr, uint32_t w)
{
    fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR | FMC_FLAG_PGAERR);
    if (fmc_word_program(addr, w) != FMC_READY || REG32(addr) != w)
        return -1;
    return 0;
}

static int meta_write(uint32_t state, uint32_t size, uint32_t crc)
{
    int r = 0;
    fmc_unlock();
    r = flash_erase_range(BOOT_META_ADDR, BOOT_FLASH_PAGE);
    if (r == 0 && state != BOOT_META_ERASED)
    {
        if (flash_program_word(BOOT_META_ADDR + 4U, size) != 0)
            r = -1;
        if (r == 0 && flash_program_word(BOOT_META_ADDR + 8U, crc) != 0)
            r = -1;
        if (r == 0 && flash_program_word(BOOT_META_ADDR + 12U, ~state) != 0)
            r = -1;
        if (r == 0 && flash_program_word(BOOT_META_ADDR + 0U, state) != 0)
            r = -1;
    }
    fmc_lock();
    return r;
}

static int dl_erase_app(void)
{
    int r;
    if (meta_write(BOOT_META_PENDING, 0U, 0U) != 0)
        return -1;
    fmc_unlock();
    r = flash_erase_range(BOOT_APP_BASE, BOOT_APP_MAX);
    fmc_lock();
    if (r == 0)
    {
        s_dl.erased = 1U;
        s_dl.complete = 0U;
        s_dl.written = 0U;
        s_dl.total_size = 0U;
        s_dl.tail_len = 0U;
        s_dl.vec_len = 0U;
        s_dl.led_mark = 0U;
        OD_RAM.x1F56_programSoftwareId[0] = 0U;
        OD_RAM.x2001_boardStatus.appSize = 0U;
    }
    return r;
}

/* 将任意长度字节流按 4 字节对齐写入 Flash（必要时先缓冲 tail） */
static int dl_write_stream(const uint8_t *p, uint32_t len)
{
    uint32_t pos = 0U;
    fmc_unlock();
    while (pos < len)
    {
        s_dl.tail[s_dl.tail_len++] = p[pos++];
        if (s_dl.tail_len == 4U)
        {
            uint32_t w;
            memcpy(&w, s_dl.tail, 4U);
            if (flash_program_word(BOOT_APP_BASE + s_dl.written, w) != 0)
            {
                fmc_lock();
                return -1;
            }
            s_dl.written += 4U;
            s_dl.tail_len = 0U;
        }
    }
    fmc_lock();
    return 0;
}

static int dl_flush_tail(void)
{
    if (s_dl.tail_len == 0U)
        return 0;
    while (s_dl.tail_len < 4U)
        s_dl.tail[s_dl.tail_len++] = 0xFFU;
    {
        uint32_t w;
        int r;
        memcpy(&w, s_dl.tail, 4U);
        fmc_unlock();
        r = flash_program_word(BOOT_APP_BASE + s_dl.written, w);
        fmc_lock();
        if (r != 0)
            return -1;
        s_dl.written += 4U;
        s_dl.tail_len = 0U;
    }
    return 0;
}

/* ---------------------------------------------------------------- CiA 302-3 OD 回调 */

/* 0x1F50:01 Program Data（Domain 流式下载，支持 SDO 分段与块传输） */
static ODR_t od_write_1f50(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t i = 0U;
    uint8_t is_eof;

    if (stream == NULL || buf == NULL || stream->subIndex != 1U)
        return ODR_SUB_NOT_EXIST;

    /* 新的下载从 offset == 0 开始 */
    if (stream->dataOffset == 0U)
    {
        s_dl.complete = 0U;
        s_dl.written = 0U;
        s_dl.total_size = 0U;
        s_dl.tail_len = 0U;
        s_dl.vec_len = 0U;
        s_dl.led_mark = 0U;
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_IN_PROGRESS;
    }

    if (stream->dataOffset + count > BOOT_APP_MAX)
    {
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_TOO_BIG;
        return ODR_DATA_LONG;
    }

    /* 先收集前 8 字节向量表，校验合法后再擦除旧 App（防止传错文件毁掉旧固件） */
    if (s_dl.vec_len < 8U)
    {
        while (i < count && s_dl.vec_len < 8U)
            s_dl.vec_buf[s_dl.vec_len++] = p[i++];

        if (s_dl.vec_len == 8U)
        {
            uint32_t sp, pc;
            memcpy(&sp, &s_dl.vec_buf[0], 4U);
            memcpy(&pc, &s_dl.vec_buf[4], 4U);
            if (!vectors_ok(sp, pc))
            {
                OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_BAD_VECTORS;
                return ODR_INVALID_VALUE;
            }
            if (!s_dl.erased)
            {
                if (dl_erase_app() != 0)
                {
                    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
                    return ODR_HW;
                }
                s_dl.vec_len = 8U; /* dl_erase_app 清零了状态，恢复标记 */
            }
            if (dl_write_stream(s_dl.vec_buf, 8U) != 0)
            {
                OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
                return ODR_HW;
            }
        }
    }

    /* 写入本块剩余字节 */
    if (i < count)
    {
        if (dl_write_stream(p + i, count - i) != 0)
        {
            OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
            return ODR_HW;
        }
    }

    stream->dataOffset += count;
    s_dl.total_size = stream->dataOffset;
    if (countWritten != NULL)
        *countWritten = count;

    if (s_dl.total_size - s_dl.led_mark >= 256U)
    {
        s_dl.led_mark = s_dl.total_size;
        led_run_toggle();
    }

    /* CANopenNode SDO 服务器在最后一包时会将 stream->dataLength 设为总长度（中间包为 0） */
    is_eof = (stream->dataLength > 0U && stream->dataOffset >= stream->dataLength) ? 1U : 0U;
    if (!is_eof)
        return ODR_PARTIAL;

    /* 下载完成：刷入不足 4 字节的尾部并计算整包 CRC32 */
    if (s_dl.total_size < 8U || s_dl.vec_len < 8U)
    {
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_BAD_VECTORS;
        return ODR_DATA_SHORT;
    }
    if (dl_flush_tail() != 0)
    {
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
        return ODR_HW;
    }

    s_dl.crc32 = boot_crc32(0U, (const uint8_t *)BOOT_APP_BASE, s_dl.total_size);
    s_dl.complete = 1U;
    OD_RAM.x1F56_programSoftwareId[0] = s_dl.crc32;
    OD_RAM.x2001_boardStatus.appSize = s_dl.total_size;
    OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
    stream->dataOffset = 0U;
    return ODR_OK;
}

/* 0x1F51:01 Program Control */
static ODR_t od_write_1f51(OD_stream_t *stream, const void *buf, OD_size_t count, OD_size_t *countWritten)
{
    uint8_t cmd;
    if (stream == NULL || buf == NULL || count != 1U)
        return ODR_TYPE_MISMATCH;
    if (stream->subIndex != 1U)
        return ODR_SUB_NOT_EXIST;

    cmd = *(const uint8_t *)buf;
    if (cmd == CO_OTA_CTRL_CLEAR)
    {
        if (dl_erase_app() != 0)
        {
            OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
            return ODR_HW;
        }
        OD_RAM.x1F51_programControl[0] = cmd;
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
        if (countWritten != NULL)
            *countWritten = 1U;
        return ODR_OK;
    }
    if (cmd == CO_OTA_CTRL_START)
    {
        if (s_dl.complete && s_dl.total_size >= 8U)
        {
            const uint32_t *v = (const uint32_t *)BOOT_APP_BASE;
            const uint32_t crc = boot_crc32(0U, (const uint8_t *)BOOT_APP_BASE, s_dl.total_size);
            if (!vectors_ok(v[0], v[1]))
            {
                OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_BAD_VECTORS;
                return ODR_DATA_DEV_STATE;
            }
            if (crc != s_dl.crc32)
            {
                OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_CRC_ERR;
                return ODR_HW;
            }
            if (meta_write(BOOT_META_VALID, s_dl.total_size, crc) != 0)
            {
                OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_FLASH_ERR;
                return ODR_HW;
            }
            OD_RAM.x1F51_programControl[0] = cmd;
            OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
            s_reset_at = micros64() + 200000U;
            if (countWritten != NULL)
                *countWritten = 1U;
            return ODR_OK;
        }
        if (app_bootable())
        {
            OD_RAM.x1F51_programControl[0] = cmd;
            OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
            s_reset_at = micros64() + 200000U;
            if (countWritten != NULL)
                *countWritten = 1U;
            return ODR_OK;
        }
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_NO_VALID_PROG;
        return ODR_DATA_DEV_STATE;
    }
    if (cmd == CO_OTA_CTRL_RESET)
    {
        OD_RAM.x1F51_programControl[0] = cmd;
        s_reset_at = micros64() + 200000U;
        if (countWritten != NULL)
            *countWritten = 1U;
        return ODR_OK;
    }
    if (cmd == CO_OTA_CTRL_STOP)
    {
        s_dl.complete = 0U;
        OD_RAM.x1F51_programControl[0] = cmd;
        if (countWritten != NULL)
            *countWritten = 1U;
        return ODR_OK;
    }
    return ODR_INVALID_VALUE;
}

/* ---------------------------------------------------------------- 交接区与入口 */

static int take_handoff(void)
{
    volatile boot_handoff_t *h = BOOT_HANDOFF;
    boot_handoff_t copy;
    int ok;
    memcpy(&copy, (const void *)h, sizeof(copy));
    h->magic = 0U;                 /* 只消费一次 */
    ok = copy.magic == BOOT_HANDOFF_MAGIC && copy.reason == BOOT_REASON_OTA
        && copy.node_id >= 1U && copy.node_id <= 127U
        && copy.check == boot_crc32(0U, (const uint8_t *)&copy,
                                    (uint32_t)((const uint8_t *)&copy.check - (const uint8_t *)&copy));
    return ok ? (int)copy.node_id : 0;
}

int main(void)
{
    uint8_t uid[12];
    int handoff_node;
    uint32_t err_info = 0U, heap_used = 0U;
    uint64_t last_us, next_blink = 0U;

    /* 无升级请求且 app 可启动：不碰任何外设直接跳转 */
    if (BOOT_HANDOFF->magic != BOOT_HANDOFF_MAGIC && app_bootable())
        jump_to_app();

    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    dwt_init();
    rcu_periph_clock_enable(RCU_GPIOB);
    GPIO_BOP(GPIOB) = GPIO_PIN_1 | GPIO_PIN_2;                 /* LED9/LED10 灭（低电平亮） */
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_1 | GPIO_PIN_2);
    bsp_can_init();

    read_uid(uid);
    handoff_node = take_handoff();
    s_node_id = handoff_node ? (uint8_t)handoff_node : (uint8_t)(20U + crc16_ccitt(uid, 12U) % 100U);

    /* 填充身份与现有元数据 */
    OD_PERSIST_COMM.x1018_identity.serialNumber = boot_crc32(0U, uid, sizeof(uid));
    if (meta_valid())
    {
        OD_RAM.x1F56_programSoftwareId[0] = meta()->crc32;
        OD_RAM.x2001_boardStatus.appSize = meta()->size;
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_OK;
    }
    else if (meta()->state == BOOT_META_PENDING)
    {
        OD_RAM.x1F57_flashStatusId[0] = CO_OTA_ST_NO_VALID_PROG;
    }

    s_ext_1f50.object = NULL;
    s_ext_1f50.read = NULL;
    s_ext_1f50.write = od_write_1f50;
    (void)OD_extension_init(OD_ENTRY_H1F50, &s_ext_1f50);

    s_ext_1f51.object = NULL;
    s_ext_1f51.read = OD_readOriginal;
    s_ext_1f51.write = od_write_1f51;
    (void)OD_extension_init(OD_ENTRY_H1F51, &s_ext_1f51);

    s_co = CO_new(NULL, &heap_used);
    (void)CO_CANinit(s_co, NULL, 1000U);
    (void)CO_CANopenInit(s_co, NULL, NULL, OD, NULL, 0U,
                         FIRST_HB_TIME_MS, SDO_SRV_TIMEOUT_MS, 0U, false, s_node_id, &err_info);
    CO_CANsetNormalMode(s_co->CANmodule);

    last_us = micros64();
    for (;;)
    {
        bsp_can_frame_t f;
        const uint64_t now = micros64();
        uint32_t dt_us = (uint32_t)(now - last_us);
        CO_NMT_reset_cmd_t reset;
        last_us = now;

        while (bsp_can_recv(&f))
        {
            s_can_act_us = now;
            if (!f.ext)
                co_driver_receive(s_co->CANmodule, (uint16_t)f.id, f.rtr ? true : false, f.len, f.data);
        }

        OD_RAM.x2001_boardStatus.busAlive = (uint8_t)((bsp_can_alive(0U, now) ? 1U : 0U)
                                                      | (bsp_can_alive(1U, now) ? 2U : 0U));

        reset = CO_process(s_co, false, dt_us, NULL);
        if (reset == CO_RESET_APP || reset == CO_RESET_COMM)
        {
            s_reset_at = now + 50000U;
        }

        co_driver_flush(s_co->CANmodule);
        bsp_can_poll(now);

        if (co_driver_last_tx_us() > s_can_act_us)
            s_can_act_us = co_driver_last_tx_us();

        /* LED10 CAN 活动灯 */
        if ((now - s_can_act_us) < CAN_LED_US)
            GPIO_BC(GPIOB) = GPIO_PIN_2;
        else
            GPIO_BOP(GPIOB) = GPIO_PIN_2;

        /* 等待时 LED9 500 ms 慢闪 */
        if (OD_RAM.x1F57_flashStatusId[0] != CO_OTA_ST_IN_PROGRESS && now >= next_blink)
        {
            next_blink = now + 500000U;
            led_run_toggle();
        }

        if (s_reset_at != 0U && now >= s_reset_at)
            NVIC_SystemReset();
    }
}
