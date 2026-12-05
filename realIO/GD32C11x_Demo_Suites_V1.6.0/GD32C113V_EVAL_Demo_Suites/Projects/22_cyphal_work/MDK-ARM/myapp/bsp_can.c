#include "bsp_can.h"
#include "gd32c11x.h"
#include "systick.h"

#include <string.h>

#define RX_RING        64U        /* 2 的幂 */
#define TX_STUCK_US    100000U    /* 邮箱持续满这么久就撤销 */
#define ALIVE_US       1000000U
#define CAN1_FILTER    14U        /* CAN1 用的过滤器从 14 号开始（CAN0 用 0~13） */

typedef struct {
    uint32_t periph;
    volatile uint32_t rx_frames, tx_frames, tx_aborts, overruns;
    uint32_t last_tsr;            /* 上次看到的 TSTAT 完成位，用来发现“有帧发成功了” */
    uint64_t full_since;          /* 三个邮箱都满的起始时间，0 = 不满 */
    volatile uint64_t last_ok_us; /* 最近一次发成功或收到帧 */
} iface_t;

static iface_t s_if[BSP_CAN_IFACES] = {{CAN0}, {CAN1}};
static bsp_can_frame_t s_ring[RX_RING];
static volatile uint16_t s_head, s_tail;

static void can_setup(uint32_t periph)
{
    can_parameter_struct p;
    uint32_t apb1 = rcu_clock_freq_get(CK_APB1);

    can_deinit(periph);
    can_struct_para_init(CAN_INIT_STRUCT, &p);
    p.working_mode = CAN_NORMAL_MODE;
    p.time_triggered = DISABLE;
    p.auto_bus_off_recovery = ENABLE;
    p.auto_wake_up = DISABLE;
    p.auto_retrans = ENABLE;
    p.rec_fifo_overwrite = DISABLE;
    p.trans_fifo_order = ENABLE;           /* 按请求顺序发，不按 ID 优先级（多帧传输同 ID） */
    /* APB1 = 60 MHz：60 / 4 = 15 MHz，15 tq = 1 + 12 + 2，采样点 13/15 = 86.7% */
    p.prescaler = (uint16_t)(apb1 / (BSP_CAN_BITRATE * 15U));
    p.resync_jump_width = CAN_BT_SJW_2TQ;
    p.time_segment_1 = CAN_BT_BS1_12TQ;
    p.time_segment_2 = CAN_BT_BS2_2TQ;
    can_init(periph, &p);
    can_interrupt_enable(periph, CAN_INT_RFNE0 | CAN_INT_RFO0);
}

static void filter_accept_all(uint16_t number)
{
    can_filter_parameter_struct flt;
    can_struct_para_init(CAN_FILTER_STRUCT, &flt);
    flt.filter_number = number;
    flt.filter_mode = CAN_FILTERMODE_MASK;
    flt.filter_bits = CAN_FILTERBITS_32BIT;
    flt.filter_list_high = 0U;
    flt.filter_list_low = 0U;
    flt.filter_mask_high = 0U;
    flt.filter_mask_low = 0U;
    flt.filter_fifo_number = CAN_FIFO0;
    flt.filter_enable = ENABLE;
    can_filter_init(&flt);
}

void bsp_can_init(void)
{
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_AF);
    rcu_periph_clock_enable(RCU_CAN0);    /* CAN1 的过滤器在 CAN0 里，CAN0 时钟必须开 */
    rcu_periph_clock_enable(RCU_CAN1);
    /* PB4（CAN1 收发器 STB）上电默认是 JTAG 的 NJTRST：关 JTAG、保留 SWD，才能当 GPIO 拉低。
     * bootloader 不调 board_init，所以放在这里 */
    gpio_pin_remap_config(GPIO_SWJ_SWDPENABLE_REMAP, ENABLE);

    /* 收发器 STB 拉低：退出待机。板上有上拉 + RC，上电默认待机，避免热插拔时的错误帧 */
    gpio_bit_reset(GPIOB, GPIO_PIN_7 | GPIO_PIN_4);
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_7 | GPIO_PIN_4);

    gpio_init(GPIOA, GPIO_MODE_IPU, GPIO_OSPEED_50MHZ, GPIO_PIN_11);      /* CAN0_RX */
    gpio_init(GPIOA, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_12);    /* CAN0_TX */
    gpio_pin_remap_config(GPIO_CAN1_REMAP, ENABLE);                       /* CAN1 → PB5/PB6 */
    gpio_init(GPIOB, GPIO_MODE_IPU, GPIO_OSPEED_50MHZ, GPIO_PIN_5);       /* CAN1_RX */
    gpio_init(GPIOB, GPIO_MODE_AF_PP, GPIO_OSPEED_50MHZ, GPIO_PIN_6);     /* CAN1_TX */

    can_setup(CAN0);
    can_setup(CAN1);
    can1_filter_start_bank(CAN1_FILTER);
    filter_accept_all(0U);
    filter_accept_all(CAN1_FILTER);

    /* 不调 FreeRTOS API，优先级不受 configMAX_SYSCALL 限制 */
    nvic_irq_enable(CAN0_RX0_IRQn, 5U, 0U);
    nvic_irq_enable(CAN1_RX0_IRQn, 5U, 0U);
}

static void rx_isr(uint8_t iface)
{
    static can_receive_message_struct m;
    iface_t *c = &s_if[iface];
    const uint64_t ts = micros64();   /* FIFO 里几帧共用进中断的时刻：都不晚于它们的实际到达 + 中断延迟 */
    if (CAN_RFIFO0(c->periph) & CAN_RFIFO0_RFO0)
    {
        CAN_RFIFO0(c->periph) = CAN_RFIFO0_RFO0;  /* 写 1 清除 */
        c->overruns++;
    }
    while ((CAN_RFIFO0(c->periph) & CAN_RFIFO0_RFL0) != 0U)
    {
        const uint16_t next = (uint16_t)((s_head + 1U) & (RX_RING - 1U));
        bsp_can_frame_t *f;
        can_message_receive(c->periph, CAN_FIFO0, &m);   /* 读完即释放 FIFO */
        c->rx_frames++;
        if (next == s_tail)
        {
            c->overruns++;
            continue;
        }
        f = &s_ring[s_head];
        f->ts_us = ts;
        f->iface = iface;
        f->ext = (m.rx_ff == CAN_FF_EXTENDED) ? 1U : 0U;
        f->id = f->ext ? m.rx_efid : m.rx_sfid;
        f->rtr = (m.rx_ft == CAN_FT_REMOTE) ? 1U : 0U;
        f->len = (m.rx_dlen > 8U) ? 8U : m.rx_dlen;
        memcpy(f->data, m.rx_data, 8U);
        s_head = next;
    }
}

/* 两个中断同优先级，不会互相打断，共用一个环形缓冲是安全的 */
void CAN0_RX0_IRQHandler(void)
{
    rx_isr(0U);
}

void CAN1_RX0_IRQHandler(void)
{
    rx_isr(1U);
}

int bsp_can_recv(bsp_can_frame_t *f)
{
    if (s_tail == s_head)
        return 0;
    *f = s_ring[s_tail];
    s_tail = (uint16_t)((s_tail + 1U) & (RX_RING - 1U));
    s_if[f->iface].last_ok_us = micros64();
    return 1;
}

int bsp_can_tx_free(uint8_t iface)
{
    const uint32_t t = CAN_TSTAT(s_if[iface].periph);
    return ((t & CAN_TSTAT_TME0) ? 1 : 0) + ((t & CAN_TSTAT_TME1) ? 1 : 0) + ((t & CAN_TSTAT_TME2) ? 1 : 0);
}

int bsp_can_send(uint8_t iface, uint32_t ext_id, const uint8_t *data, uint8_t len)
{
    static can_trasnmit_message_struct m;   /* 只在一个任务里调用 */
    if (iface >= BSP_CAN_IFACES || len > 8U)
        return 0;
    m.tx_sfid = 0U;
    m.tx_efid = ext_id & 0x1FFFFFFFU;
    m.tx_ff = CAN_FF_EXTENDED;
    m.tx_ft = CAN_FT_DATA;
    m.tx_dlen = len;
    m.fd_flag = CAN_FDF_CLASSIC;
    m.fd_brs = 0U;
    m.fd_esi = 0U;
    memcpy(m.tx_data, data, len);
    if (can_message_transmit(s_if[iface].periph, &m) == CAN_NOMAILBOX)
        return 0;
    s_if[iface].tx_frames++;
    return 1;
}

void bsp_can_poll(uint64_t now_us)
{
    uint8_t i;
    for (i = 0U; i < BSP_CAN_IFACES; i++)
    {
        iface_t *c = &s_if[i];
        const uint32_t tsr = CAN_TSTAT(c->periph);
        /* MTF0/1/2（bit 0/8/16）：邮箱发送完成；MTFNERR（bit 1/9/17）：成功。写 1 清除 */
        const uint32_t ok = tsr & (CAN_TSTAT_MTFNERR0 | CAN_TSTAT_MTFNERR1 | CAN_TSTAT_MTFNERR2);
        if (ok != 0U)
        {
            c->last_ok_us = now_us;
            CAN_TSTAT(c->periph) = tsr & (CAN_TSTAT_MTF0 | CAN_TSTAT_MTF1 | CAN_TSTAT_MTF2);
        }
        if (bsp_can_tx_free(i) == 0)
        {
            if (c->full_since == 0U)
                c->full_since = now_us;
            else if (now_us - c->full_since > TX_STUCK_US)
            {
                /* 没人应答：撤销，免得旧帧永远占着邮箱 */
                can_transmission_stop(c->periph, CAN_MAILBOX0);
                can_transmission_stop(c->periph, CAN_MAILBOX1);
                can_transmission_stop(c->periph, CAN_MAILBOX2);
                c->tx_aborts += 3U;
                c->full_since = 0U;
            }
        }
        else
        {
            c->full_since = 0U;
        }
    }
}

int bsp_can_alive(uint8_t iface, uint64_t now_us)
{
    const uint64_t t = s_if[iface].last_ok_us;
    return t != 0U && now_us - t < ALIVE_US;
}

void bsp_can_stats(uint8_t iface, bsp_can_stats_t *s)
{
    const iface_t *c = &s_if[iface];
    const uint32_t err = CAN_ERR(c->periph);
    s->rx_frames = c->rx_frames;
    s->tx_frames = c->tx_frames;
    s->tx_aborts = c->tx_aborts;
    s->rx_overruns = c->overruns;
    s->tec = (uint8_t)(err >> 16);
    s->rec = (uint8_t)(err >> 24);
    s->warning = (err & CAN_ERR_WERR) ? 1U : 0U;
    s->passive = (err & CAN_ERR_PERR) ? 1U : 0U;
    s->bus_off = (err & CAN_ERR_BOERR) ? 1U : 0U;
    s->last_error = (uint8_t)((err >> 4) & 0x7U);
}
