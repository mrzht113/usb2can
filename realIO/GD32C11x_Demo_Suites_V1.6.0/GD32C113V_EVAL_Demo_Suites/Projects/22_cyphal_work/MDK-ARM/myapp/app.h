#ifndef APP_H
#define APP_H

/*
 * 应用：两个 FreeRTOS 任务
 *   io_task      软件 I2C（9555、EEPROM）、ADC、DAC、LED，10 ms 周期。I2C 只在这个任务里访问，不需要互斥
 *   cyphal_task  libcanard 节点：收发 CAN、心跳、状态主题、命令主题、GetInfo、CyIO 卡件协议，1 ms 周期
 * 两个任务之间通过 g_app（单字节 / 单字的读写是原子的）和几个请求标志交换数据。
 *
 * 节点 ID 的来源（优先级从高到低）：
 *   1. P1 排针跳线：9555 P1 口，插跳线帽的位 = 1，低 7 位非 0 就用它
 *   2. EEPROM 里保存的 ID（发现 ID 冲突后自动改选的，会存下来）
 *   3. 由芯片 UID 算出：20 + UID 哈希 % 100
 * 运行中收到“别的节点用了我的 ID”的帧（CAN 控制器收不到自己发的帧，所以一定是别人）：
 *   ID 来自跳线 → 只报健康状态 WARNING；否则改选一个没见过的 ID 并存入 EEPROM。
 */
#include <stdint.h>

#define APP_HW_VERSION   0x0100U      /* 1.0 */
#define APP_SW_MAJOR     1U
#define APP_SW_MINOR     5U      /* 1.1：bootloader、Cyphal 升级；1.3：CyIO 卡件协议；1.4：Sync 超时下限可配（默认 500 ms）；
                                    1.5：CyIO 协议版本 2——时间同步（LED 与控制器同相闪烁）、检查控制器协议版本 */
#define APP_NODE_NAME    "org.claude.gd32c113.io"

/* CyIO 卡件型号（与 Config_Logic 硬件组态的型号一致）：8 DI（P1 跳线）、8 DO（LED1~8）、1 AI（电位器）、1 AO（DAC） */
#define CYIO_CARD_MODEL  "GDIO8"
#define CARD_N_DI        8U
#define CARD_N_DO        8U
#define CARD_N_AI        1U
#define CARD_N_AO        1U

/* 输出由谁决定（g_app.ctrl） */
#define CTRL_NONE        0U   /* 没见过 CyIO 控制器：沿用 1101 命令 / LED 自动模式 */
#define CTRL_ACTIVE      1U   /* 控制器 RUN、Sync 正常：执行控制器的输出 */
#define CTRL_SAFE        2U   /* 见过控制器但现在停止 / Sync 超时 / 强制安全：安全状态 */

/* Cyphal 端口 */
#define SUBJECT_HEARTBEAT 7509U       /* uavcan.node.Heartbeat.1.0 */
#define SUBJECT_STATUS    1100U       /* 本节点 IO 状态，100 ms */
#define SUBJECT_COMMAND   1101U       /* 命令：u8 目标节点（0xFF 全部），u8 LED 位图，[u16 DAC] */
#define SERVICE_GET_INFO  430U        /* uavcan.node.GetInfo.1.0 */

#define LED_AUTO          0xFFFFU     /* LED 自动模式：显示节点 ID + 心跳位 */

/* 状态标志 */
#define APP_F_EEPROM_OK   0x01U
#define APP_F_9555_OK     0x02U
#define APP_F_ID_JUMPER   0x04U
#define APP_F_ID_CONFLICT 0x08U
#define APP_F_ID_EEPROM   0x10U
#define APP_F_EEPROM_WP   0x20U     /* EEPROM 能读、不能写（#WC 为高）：上电次数、节点 ID 不能保存 */

typedef struct {
    /* io_task 写 */
    volatile uint16_t adc;
    volatile uint8_t inputs;          /* 9555 P1 原始值（跳线：插上为 0） */
    volatile uint8_t leds;            /* 当前 LED 位图（1 = 亮） */
    volatile uint32_t boot_count;
    volatile uint8_t flags;
    volatile uint8_t io_ready;        /* 上电读完跳线、EEPROM 后置 1，cyphal_task 才开始 */
    volatile uint8_t node_id;         /* 当前节点 ID */
    /* cyphal_task 写，io_task 执行 */
    volatile uint16_t led_cmd;        /* LED_AUTO 或位图 */
    volatile uint16_t dac;
    volatile uint8_t save_node_id;    /* 非 0：请求把这个 ID 存进 EEPROM */
    /* CyIO（cyphal_task 写，io_task 执行） */
    volatile uint8_t ctrl;            /* CTRL_* */
    volatile uint8_t do_out;          /* 控制器要求的 DO 位图 */
    volatile int16_t ao_out;          /* 控制器要求的 AO，0~32000 */
    volatile uint8_t safe_hold;       /* 安全状态：0 清零，1 保持 */
    volatile uint32_t lamp_until_ms;  /* 灯测试（全部 DO 亮）截止时间 */
    volatile uint32_t identify_until_ms;  /* 找卡件：LED9 快闪截止时间 */
    /* io_task 写：实际执行的输出（Input 里回读） */
    volatile int16_t ao_applied;      /* 0~32000 */
} app_state_t;

extern app_state_t g_app;

void io_task(void *arg);
void cyphal_task(void *arg);

/* 控制器时间（毫秒，低 32 位）：已与控制器对时（最近 3 s 内有有效的时间同步）返回 1，否则返回 0、*ms 不变。
 * 任何任务都可调用；io_task 用它决定 LED 闪烁的相位，各卡件因而同步闪烁 */
int app_controller_time_ms(uint32_t *ms);

#endif
