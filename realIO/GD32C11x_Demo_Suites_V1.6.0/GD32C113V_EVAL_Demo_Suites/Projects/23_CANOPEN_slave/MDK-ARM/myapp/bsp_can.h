#ifndef BSP_CAN_H
#define BSP_CAN_H

/*
 * 两路 CAN，经典 CAN 1 Mbit/s，采样点 86.7%，与 22_cyphal_work 硬件引脚完全一致：
 *   接口 0：CAN0，PA11 RX / PA12 TX，收发器 U8 TJA1044，STB = PB7
 *   接口 1：CAN1，PB5 RX / PB6 TX（重映射），收发器 U9 TJA1044，STB = PB4
 * CANopen 使用 11 位标准帧（支持数据帧与 RTR 远程帧）：
 *   - 发送：向活跃接口（或双路）发送；某一路没接或没人应答时，邮箱持续满 100 ms 自动撤销，不拖住另一路。
 *   - 接收：两路 FIFO0 中断放进同一个环形缓冲（带接口号与中断时刻微秒时间戳），过滤器全收由协议栈筛选。
 */
#include <stdint.h>

#define BSP_CAN_IFACES  2U
#define BSP_CAN_BITRATE 1000000U

typedef struct {
    uint64_t ts_us;      /* 接收中断里记下的时刻（micros64） */
    uint32_t id;         /* 11 位或 29 位 */
    uint8_t iface;
    uint8_t ext;
    uint8_t rtr;
    uint8_t len;
    uint8_t data[8];
} bsp_can_frame_t;

typedef struct {
    uint32_t rx_frames, tx_frames;
    uint32_t tx_aborts;     /* 没人应答被撤销的帧 */
    uint32_t rx_overruns;   /* 环形缓冲满、硬件 FIFO 溢出 */
    uint8_t tec, rec;
    uint8_t bus_off, passive, warning;
    uint8_t last_error;     /* 0 无 1 填充 2 格式 3 应答 4 位隐性 5 位显性 6 CRC */
} bsp_can_stats_t;

void bsp_can_init(void);
/* 发送 11 位标准帧（CANopen 用）：1 = 放进了邮箱，0 = 邮箱满 */
int bsp_can_send_std(uint8_t iface, uint16_t std_id, uint8_t rtr, const uint8_t *data, uint8_t len);
/* 1 = 取到一帧 */
int bsp_can_recv(bsp_can_frame_t *f);
int bsp_can_tx_free(uint8_t iface);
/* 周期调用（1 ms）：撤销长时间发不出去的帧 */
void bsp_can_poll(uint64_t now_us);
/* 这一路最近 1 s 内有帧成功发出或收到帧：接在有其它节点的总线上 */
int bsp_can_alive(uint8_t iface, uint64_t now_us);
void bsp_can_stats(uint8_t iface, bsp_can_stats_t *s);

#endif
