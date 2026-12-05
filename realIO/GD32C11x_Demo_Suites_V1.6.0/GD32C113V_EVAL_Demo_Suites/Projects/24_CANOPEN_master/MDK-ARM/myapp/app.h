#ifndef APP_H
#define APP_H

/*
 * GD32C113 IO 板：CANopen 主站（Master，架构与 22_cyphal_work / 23_CANOPEN 一致）
 *   io_task       软件 I2C（TCA9555、M24C64）、ADC（电位器）、DAC、LED1~9，10 ms 周期
 *   canopen_task  CANopenNode v4 主站（NMT Master、SDO Client/Server、SYNC Producer、EMCY 监控、
 *                 动态发现从站、RPDO1/TPDO1 联动控制、USART0 命令行、CiA 302-3 自身 OTA），1 ms 周期
 *
 * 主站固定 Node-ID = 1（0x01），避免与 23_CANOPEN 从站（UID 哈希 20..119）冲突。
 */
#include <stdint.h>

#ifndef FW_RELEASE
#define FW_RELEASE       0
#endif

#define MASTER_NODE_ID   1U           /* 主站节点 ID 固定为 1 */

#define APP_HW_VERSION   0x0100U      /* 1.0 */
#define APP_SW_MAJOR     1U
#define APP_SW_MINOR     0U
#define APP_SW_VERSION   (((uint32_t)APP_SW_MAJOR << 16) | (uint32_t)APP_SW_MINOR)
#define APP_DEVICE_NAME  "GD32C113_CANOPEN_MST"
#define APP_HW_VER_STR   "1.0"
#define APP_SW_VER_STR   "1.0"

/* 状态标志（与 22_cyphal_work / 23_CANOPEN 对齐） */
#define APP_F_EEPROM_OK   0x01U
#define APP_F_9555_OK     0x02U
#define APP_F_ID_JUMPER   0x04U
#define APP_F_ID_CONFLICT 0x08U
#define APP_F_ID_EEPROM   0x10U
#define APP_F_EEPROM_WP   0x20U

typedef struct {
    /* io_task 写 */
    volatile uint16_t adc;            /* 主站 PB0 电位器 0~4095（联动透传给从站 DAC） */
    volatile uint8_t  inputs_raw;     /* 9555 P1 原始值（插跳线为 0） */
    volatile uint8_t  di_bits;        /* 规范化 DI（插跳线为 1：非 0 时作为手动 DO 镜像发给从站） */
    volatile uint8_t  leds;           /* 主站 LED1~8 当前位图 */
    volatile uint32_t boot_count;
    volatile uint8_t  flags;          /* APP_F_* */
    volatile uint8_t  io_ready;
    volatile uint8_t  node_id;        /* 主站固定为 MASTER_NODE_ID (1) */
    volatile uint16_t dac_applied;

    /* canopen_task 写，io_task 执行 */
    volatile uint8_t  online_slaves;  /* 当前在线从站数量 */
    volatile uint8_t  master_do_out;  /* 当前下发给从站的 DO 位图（同步显示在主站 LED1~8） */
    volatile uint16_t dac_cmd;        /* 主站本地 DAC 输出（可映射在线从站 AI 回读） */
} app_state_t;

extern app_state_t g_app;

void io_task(void *arg);
void canopen_task(void *arg);

#endif
