#ifndef APP_H
#define APP_H

/*
 * GD32C113 IO 板：CANopen 节点（架构与 22_cyphal_work 一致）
 *   io_task       软件 I2C（TCA9555、M24C64）、ADC、DAC、LED，10 ms 周期。I2C 只在这个任务里访问
 *   canopen_task  CANopenNode v4：双路 CAN0/CAN1 1 Mbit/s，NMT/HB、SDO、EMCY、SYNC、TPDO1/RPDO1、OTA 交接，1 ms 周期
 *
 * 节点 ID 的来源（与 22_cyphal_work 完全一致，优先级从高到低，合法范围 1..127）：
 *   1. P1 排针跳线：9555 P1 口，插跳线帽的位 = 1，低 7 位非 0 就用它
 *   2. EEPROM 里保存的 ID
 *   3. 由芯片 UID 算出：20 + UID 哈希 % 100
 */
#include <stdint.h>

#ifndef FW_RELEASE
#define FW_RELEASE       0
#endif

#define APP_HW_VERSION   0x0100U      /* 1.0 */
#define APP_SW_MAJOR     1U
#define APP_SW_MINOR     0U
#define APP_SW_VERSION   (((uint32_t)APP_SW_MAJOR << 16) | (uint32_t)APP_SW_MINOR)
#define APP_DEVICE_NAME  "GD32C113_CANOPEN_IO"
#define APP_HW_VER_STR   "1.0"
#define APP_SW_VER_STR   "1.0"

/* 状态标志（与 22_cyphal_work 对齐） */
#define APP_F_EEPROM_OK   0x01U
#define APP_F_9555_OK     0x02U
#define APP_F_ID_JUMPER   0x04U
#define APP_F_ID_CONFLICT 0x08U
#define APP_F_ID_EEPROM   0x10U
#define APP_F_EEPROM_WP   0x20U     /* EEPROM 能读、不能写（#WC 为高） */

/* LED 控制模式（OD 0x2002） */
#define LED_MODE_MANUAL   0U        /* LED1~8 执行 DO（0x6200:01 / RPDO1） */
#define LED_MODE_AUTO     1U        /* LED1~8 低 7 位显示节点 ID，最高位 1 Hz 闪 */

/* CANopen NMT 状态映射给 LED9 运行灯 */
#define NMT_LED_INIT      0U
#define NMT_LED_PREOP     1U        /* 慢闪（0.5 Hz） */
#define NMT_LED_OP        2U        /* 正常 1 Hz 闪 */
#define NMT_LED_STOPPED   3U        /* 4 Hz 快闪 */

typedef struct {
    /* io_task 写 */
    volatile uint16_t adc;            /* PB0 电位器 0~4095 */
    volatile uint8_t  inputs_raw;     /* 9555 P1 原始值（插跳线为 0） */
    volatile uint8_t  di_bits;        /* 规范化 DI（插跳线为 1，对应 OD 0x6000:01） */
    volatile uint8_t  leds;           /* 当前实际输出的 LED1~8 位图（1 = 亮） */
    volatile uint32_t boot_count;
    volatile uint8_t  flags;          /* APP_F_* */
    volatile uint8_t  io_ready;       /* 上电读完跳线、EEPROM 后置 1，canopen_task 才启动 */
    volatile uint8_t  node_id;        /* CANopen 节点 ID (1..127) */
    volatile uint16_t dac_applied;    /* 当前实际 DAC 值 0~4095 */

    /* canopen_task 写，io_task 执行 */
    volatile uint8_t  led_mode;       /* LED_MODE_* */
    volatile uint8_t  do_cmd;         /* DO 输出命令（OD 0x6200:01） */
    volatile uint16_t dac_cmd;        /* DAC 输出命令 0~4095（OD 0x6411:01） */
    volatile uint8_t  nmt_led;        /* NMT_LED_* */
    volatile uint8_t  save_node_id;   /* 非 0：请求把新节点 ID 存进 EEPROM */
} app_state_t;

extern app_state_t g_app;

void io_task(void *arg);
void canopen_task(void *arg);

#endif
