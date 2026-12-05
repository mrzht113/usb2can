#ifndef BSP_CAN_H
#define BSP_CAN_H

/*
 * 两路 CAN，经典 CAN 1 Mbit/s，采样点 86.7%，作为 Cyphal 冗余接口同时使用：
 *   接口 0：CAN0，PA11 RX / PA12 TX，收发器 U8 TJA1044，STB = PB7
 *   接口 1：CAN1，PB5 RX / PB6 TX（重映射），收发器 U9 TJA1044，STB = PB4
 * 同一个传输在两路上各发一份，接收端（libcanard）按传输 ID 去重。只接了一路也能正常工作。
 * 接收：各自 FIFO0 中断放进同一个环形缓冲（带接口号）；过滤器全收，由协议栈自己筛。
 * 发送：3 个邮箱按请求顺序发送（Cyphal 多帧同一 ID，必须保持顺序）。
 * 某一路没接或没人应答时，帧会一直占着邮箱重发：bsp_can_poll 发现邮箱持续满 100 ms 就撤销，
 * 这一路不会拖住另一路，接上后自动恢复。
 */
#include <stdint.h>

#define BSP_CAN_IFACES  2U
#define BSP_CAN_BITRATE 1000000U

typedef struct {
    uint64_t ts_us;      /* 接收中断里记下的时刻（micros64）：时间同步要用真实的到达时刻，任务轮询会晚 1~2 ms */
    uint32_t id;         /* 29 位或 11 位 */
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
/* 1 = 放进了邮箱，0 = 邮箱满 */
int bsp_can_send(uint8_t iface, uint32_t ext_id, const uint8_t *data, uint8_t len);
/* 1 = 取到一帧 */
int bsp_can_recv(bsp_can_frame_t *f);
int bsp_can_tx_free(uint8_t iface);
/* 周期调用（1 ms）：撤销长时间发不出去的帧 */
void bsp_can_poll(uint64_t now_us);
/* 这一路最近 1 s 内有帧成功发出或收到帧：接在有其它节点的总线上 */
int bsp_can_alive(uint8_t iface, uint64_t now_us);
void bsp_can_stats(uint8_t iface, bsp_can_stats_t *s);

#endif
