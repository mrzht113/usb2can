/*
 * IO 任务：9555（LED1~8、P1 跳线）、M24C64（配置记录、跨页自检）、ADC、DAC、LED9 运行灯。
 * 与 22_cyphal_work/MDK-ARM/myapp/io_task.c 保持一致：软件 I2C 只在此任务中访问，无需互斥锁。
 */
#include "app.h"
#include "board.h"
#include "device_9555.h"
#include "device_m24c64.h"
#include "mydrivers_i2c.h"
#include "systick.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

#define TCA9555_ADDR8   0x42U   /* A0 = 1（实测） */

/* EEPROM 布局（与 22_cyphal_work 一致） */
#define EE_CFG_ADDR     0x0000U /* 配置记录，16 字节 */
#define EE_TEST_ADDR    0x0110U /* 自检区，40 字节，跨越 0x0120 页边界 */
#define EE_TEST_LEN     40U
#define EE_MAGIC        0x5943494FUL   /* "OICY" */

typedef struct {
    uint32_t magic;
    uint32_t boot_count;
    uint8_t  node_id;        /* 0 = 没保存 */
    uint8_t  reserved[5];
    uint16_t crc;
} ee_cfg_t;

app_state_t g_app;

static device_9555_handle_t s_9555;
static m24c64_t s_ee;
static ee_cfg_t s_cfg;

/* ---------------------------------------------------------------- 9555 接到软件 I2C */

static int tca_write(uint8_t dev_addr, uint8_t reg, uint8_t *data, uint16_t len)
{
    return MyI2C_Mem_Write(&tca9555, dev_addr, &reg, 1, data, len);
}

static int tca_read(uint8_t dev_addr, uint8_t reg, uint8_t *data, uint16_t len)
{
    return MyI2C_Mem_Read(&tca9555, dev_addr, &reg, 1, data, len);
}

static const device_9555_i2c_ops_t s_tca_ops = {tca_write, tca_read, NULL};

/* ---------------------------------------------------------------- EEPROM 配置记录 */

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

static int cfg_save(void)
{
    s_cfg.magic = EE_MAGIC;
    s_cfg.crc = crc16_ccitt((const uint8_t *)&s_cfg, sizeof(s_cfg) - 2U);
    return m24c64_write(&s_ee, EE_CFG_ADDR, (const uint8_t *)&s_cfg, sizeof(s_cfg));
}

static int ee_selftest(uint32_t seed)
{
    uint8_t w[EE_TEST_LEN], r[EE_TEST_LEN];
    uint32_t i;
    for (i = 0U; i < EE_TEST_LEN; i++)
        w[i] = (uint8_t)(seed * 31U + i * 7U);
    if (m24c64_write(&s_ee, EE_TEST_ADDR, w, EE_TEST_LEN) != 0)
        return -1;
    memset(r, 0, sizeof(r));
    if (m24c64_read(&s_ee, EE_TEST_ADDR, r, EE_TEST_LEN) != 0)
        return -1;
    return memcmp(w, r, EE_TEST_LEN) == 0 ? 0 : -2;
}

static uint8_t uid_node_id(void)
{
    uint8_t uid[12];
    board_uid(uid);
    return (uint8_t)(20U + crc16_ccitt(uid, sizeof(uid)) % 100U); /* 20..119，合法 CANopen ID */
}

/* ---------------------------------------------------------------- 启动 */

static void io_start(void)
{
    uint8_t in = 0xFFU;
    uint8_t jumper;
    uint8_t flags = 0U;
    int r;

    MyI2C_Init();
    MyI2C_Recover(&tca9555);

    /* 9555：P0 输出（LED1~8，写 1 灭），P1 输入（P1 跳线） */
    device_9555_init(&s_9555, TCA9555_ADDR8, &s_tca_ops);
    if (device_9555_write_port(&s_9555, 0, 0xFFU) == 0 && device_9555_set_dir(&s_9555, 0, 0x00U) == 0
        && device_9555_set_dir(&s_9555, 1, 0xFFU) == 0 && device_9555_read_port(&s_9555, 1, &in) == 0)
    {
        flags |= APP_F_9555_OK;
    }
    g_app.inputs_raw = in;
    g_app.di_bits = (uint8_t)(~in);
    jumper = (uint8_t)(~in & 0x7FU);

    /* EEPROM：配置记录 + 跨页自检 */
    memset(&s_cfg, 0, sizeof(s_cfg));
    if (m24c64_init(&s_ee, &m24c64, M24C64_ADDR8) == 0
        && m24c64_read(&s_ee, EE_CFG_ADDR, (uint8_t *)&s_cfg, sizeof(s_cfg)) == 0)
    {
        if (s_cfg.magic != EE_MAGIC || s_cfg.crc != crc16_ccitt((const uint8_t *)&s_cfg, sizeof(s_cfg) - 2U))
        {
            memset(&s_cfg, 0, sizeof(s_cfg));
        }
        s_cfg.boot_count++;
        r = cfg_save();
        if (r == M24C64_E_WP)
        {
            flags |= APP_F_EEPROM_WP;
        }
        else if (r == 0 && ee_selftest(s_cfg.boot_count) == 0)
        {
            flags |= APP_F_EEPROM_OK;
        }
    }
    g_app.boot_count = s_cfg.boot_count;

    if (jumper != 0U && jumper <= 127U)
    {
        g_app.node_id = jumper;
        flags |= APP_F_ID_JUMPER;
    }
    else if ((flags & APP_F_EEPROM_OK) && s_cfg.node_id >= 1U && s_cfg.node_id <= 127U)
    {
        g_app.node_id = s_cfg.node_id;
        flags |= APP_F_ID_EEPROM;
    }
    else
    {
        g_app.node_id = uid_node_id();
    }
    g_app.flags = flags;
    g_app.led_mode = LED_MODE_AUTO; /* 默认低 7 位显示节点 ID + 最高位闪烁，写入 DO 后自动切手动 */

    printf("\r\n[io] 9555 %s, inputs 0x%02X, EEPROM %s, boot #%lu, node-ID %u (0x%02X, %s)\r\n",
           (flags & APP_F_9555_OK) ? "ok" : "FAIL", in,
           (flags & APP_F_EEPROM_OK) ? "ok" : (flags & APP_F_EEPROM_WP) ? "WRITE-PROTECTED (#WC high)" : "FAIL",
           (unsigned long)s_cfg.boot_count, g_app.node_id, g_app.node_id,
           (flags & APP_F_ID_JUMPER) ? "jumper" : (flags & APP_F_ID_EEPROM) ? "eeprom" : "uid");
    g_app.io_ready = 1U;
}

/* ---------------------------------------------------------------- 周期任务（10 ms） */

void io_task(void *arg)
{
    TickType_t last;
    uint32_t tick = 0U;
    uint8_t leds_written = 0x00U, leds = 0x00U;
    uint16_t dac_written = 0xFFFFU;
    (void)arg;

    io_start();
    last = xTaskGetTickCount();
    for (;;)
    {
        uint8_t in;
        uint32_t ms;
        uint16_t dac;

        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
        tick++;
        ms = (uint32_t)xTaskGetTickCount();

        /* 跳线 / DI 输入 */
        if (device_9555_read_port(&s_9555, 1, &in) == 0)
        {
            g_app.inputs_raw = in;
            g_app.di_bits = (uint8_t)(~in);
            g_app.flags |= APP_F_9555_OK;
        }
        else
        {
            g_app.flags &= (uint8_t)~APP_F_9555_OK;
            MyI2C_Recover(&tca9555);
        }

        /* LED1~8 输出：NMT STOPPED 时清零，AUTO 模式显示节点 ID，否则输出 DO 命令 */
        if (g_app.nmt_led == NMT_LED_STOPPED)
        {
            leds = 0x00U;
        }
        else if (g_app.led_mode == LED_MODE_AUTO)
        {
            leds = (uint8_t)((g_app.node_id & 0x7FU) | (((ms / 500U) & 1U) ? 0x80U : 0U));
        }
        else
        {
            leds = g_app.do_cmd;
        }

        if (leds != leds_written || (tick % 100U) == 0U)
        {
            if (device_9555_write_port(&s_9555, 0, (uint8_t)~leds) == 0)
            {
                leds_written = leds;
                if ((tick % 100U) == 0U)
                    (void)device_9555_set_dir(&s_9555, 0, 0x00U);
            }
        }
        g_app.leds = leds_written;

        /* ADC / DAC */
        g_app.adc = board_adc_read();
        dac = (g_app.nmt_led == NMT_LED_STOPPED) ? 0U : g_app.dac_cmd;
        if (dac > 4095U)
            dac = 4095U;
        if (dac != dac_written)
        {
            dac_written = dac;
            board_dac_write(dac_written);
        }
        g_app.dac_applied = dac_written;

        /* 若请求保存新节点 ID 到 EEPROM */
        if (g_app.save_node_id != 0U)
        {
            s_cfg.node_id = g_app.save_node_id;
            g_app.save_node_id = 0U;
            if (cfg_save() == 0)
                g_app.flags |= APP_F_ID_EEPROM;
        }

        /* LED9 运行灯：OP 1 Hz 闪；PRE-OP 0.5 Hz 慢闪；STOPPED 4 Hz 快闪 */
        if (g_app.nmt_led == NMT_LED_STOPPED)
            board_led_run((ms / 125U) & 1U);
        else if (g_app.nmt_led == NMT_LED_PREOP)
            board_led_run((ms / 1000U) & 1U);
        else
            board_led_run((ms / 500U) & 1U);
    }
}
