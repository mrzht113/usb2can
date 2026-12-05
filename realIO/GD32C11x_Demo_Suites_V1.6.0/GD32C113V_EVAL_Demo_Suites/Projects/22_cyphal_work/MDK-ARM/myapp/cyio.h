/*
 * （本文件复制自 Config_Logic/middleware/include/dpumw/cyio.h，修改请以那边为准）
 * CyIO：基于 Cyphal/CAN（v1.0）的控制器 ↔ IO 卡件协议，版本 2。
 * 控制器（DPU / vmdpu）与卡件（如 GD32C113 IO 板）共用本头文件：只有常量和编解码函数，纯 C99，无依赖。
 * 规范见 docs/Cyphal卡件协议CyIO.md。
 *
 * 端口（节点 ID n = 卡件的 Cyphal 节点 ID）：
 *   主题 2000        Sync          控制器 → 全部卡件（广播）：运行模式、周期计数、期望周期
 *   主题 2001        Group         控制器 → 一组卡件（组播）：按 32 位组掩码执行命令
 *   主题 2100 + n    Output        控制器 → 卡件 n：DO 位、AO 值（卡件的“执行”）
 *   主题 2300 + n    Input         卡件 n → 控制器：DI、AI、DO/AO 回读、状态（卡件的“读取”）
 *   主题 2500 + n    Diag          卡件 n → 控制器：模块 / 通道诊断（1 s 一次，变化时立即）
 *   服务 200         Describe      型号、通道数、组掩码、安全模式
 *   服务 201         Read          按需读取 Input 或 Diag
 *   服务 435         uavcan.node.ExecuteCommand：标准命令 + 下面的 CYIO_CMD_*
 *   主题 7168        uavcan.time.Synchronization.1.0：控制器是时间主站，1 s 一次（版本 2 起）
 *   另有标准的 7509 Heartbeat、430 GetInfo。
 *
 * 所有多字节整数小端序；AI / AO 原始值为 INT，正常量程 0~32000（与 Config_Logic 诊断规则一致）。
 * 通道顺序（诊断位、描述）：DI、DO、AI、AO。
 */
#ifndef DPUMW_CYIO_H
#define DPUMW_CYIO_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 协议版本：Sync 第 6 字节、Describe 应答第 0 字节。双方都解析并检查：
 *   1  初版
 *   2  时间同步（主题 7168，卡件的闪烁与控制器时间同相）、Input 标志 CYIO_IN_TIME_SYNCED、双方检查版本
 * 规则：新版本只增加消息 / 字段 / 标志位，不改已有字段的含义；所以对方版本 >= CYIO_VERSION_MIN 就能通讯，
 * 新功能按双方较小的版本启用。低于 CYIO_VERSION_MIN 的对方不再支持（控制器报“协议版本不兼容”，不绑定该卡件）。 */
#define CYIO_VERSION            2U
#define CYIO_VERSION_MIN        1U

static inline int cyio_version_ok(unsigned peer_version)
{
    return peer_version >= CYIO_VERSION_MIN;
}

#define CYIO_SUBJECT_SYNC       2000U
#define CYIO_SUBJECT_GROUP      2001U
#define CYIO_SUBJECT_OUTPUT     2100U   /* + 节点 ID */
#define CYIO_SUBJECT_INPUT      2300U   /* + 节点 ID */
#define CYIO_SUBJECT_DIAG       2500U   /* + 节点 ID */
#define CYIO_SERVICE_DESCRIBE   200U
#define CYIO_SERVICE_READ       201U
#define CYIO_SERVICE_EXECUTE    435U    /* uavcan.node.ExecuteCommand.1.1 */
#define CYIO_SUBJECT_TIME       7168U   /* uavcan.time.Synchronization.1.0（标准固定主题） */

#define CYIO_MAX_DIGITAL        64U     /* 每种数字量最多通道数 */
#define CYIO_MAX_ANALOG         16U     /* 每种模拟量最多通道数 */
#define CYIO_MODEL_LEN          16U
#define CYIO_ANALOG_MAX         32000

/* ---------------------------------------------------------------- Sync（广播） */
enum cyio_mode {
    CYIO_MODE_STOP = 0,         /* 控制器停止：卡件输出进入安全状态 */
    CYIO_MODE_RUN = 1,          /* 运行：卡件执行 Output */
    CYIO_MODE_SAFE = 2,         /* 强制安全（急停）：同 STOP，且在下一个 RUN 之前忽略 Output */
};

typedef struct {
    uint8_t mode;               /* cyio_mode */
    uint16_t cycle;             /* 控制器 IO 周期计数，卡件在 Input 里回显 */
    uint16_t period_ms;         /* Sync 周期；卡件超时 = max(3 × period, 最小超时) 未收到 Sync 即进入安全状态 */
    uint8_t flags;              /* bit0：本周期随后会发 Output */
    uint8_t version;            /* 解码得到的控制器协议版本（编码时总是写 CYIO_VERSION） */
} cyio_sync_t;
#define CYIO_SYNC_SIZE 7U       /* 单帧 */

/* ---------------------------------------------------------------- Group（组播） */
enum cyio_group_cmd {
    CYIO_GROUP_IDENTIFY = 1,    /* 闪灯找卡件，参数 u16 毫秒 */
    CYIO_GROUP_SAFE = 2,        /* 输出进入安全状态，直到下一个 RUN 的 Sync */
    CYIO_GROUP_LATCH = 3,       /* 立即采样并发布 Input */
    CYIO_GROUP_CLEAR_FAULTS = 4,
    CYIO_GROUP_LAMP_TEST = 5,   /* 全部 DO 置 1，参数 u16 毫秒（只在非 RUN 时执行） */
};

typedef struct {
    uint32_t groups;            /* 目标组掩码：卡件的组掩码与之相与非 0 才执行；0xFFFFFFFF = 全部 */
    uint8_t command;            /* cyio_group_cmd */
    uint16_t arg;
} cyio_group_t;
#define CYIO_GROUP_SIZE 7U      /* 单帧 */

/* ---------------------------------------------------------------- 卡件描述 / 过程数据 */
typedef struct {
    uint8_t version;            /* 解码得到的卡件协议版本（编码时总是写 CYIO_VERSION） */
    char model[CYIO_MODEL_LEN]; /* 与 Config_Logic 硬件组态的型号一致，如 "GDIO8"，以 0 结尾 */
    uint8_t n_di, n_do, n_ai, n_ao;
    uint32_t groups;            /* 所属组（默认 bit0） */
    uint8_t safe_hold;          /* 安全状态：0 输出清零，1 保持最后的值 */
    uint16_t timeout_ms;        /* 当前 Sync 超时 */
} cyio_describe_t;

typedef struct {
    uint16_t cycle;             /* Output：控制器周期；Input：采样时最近一次 Sync 的周期 */
    uint8_t flags;              /* Output：bit0 有效。Input：CYIO_IN_* */
    uint8_t n_do;
    uint8_t n_ao;
    uint8_t n_di;
    uint8_t n_ai;
    uint8_t dout[CYIO_MAX_DIGITAL / 8];
    int16_t ao[CYIO_MAX_ANALOG];
    uint8_t din[CYIO_MAX_DIGITAL / 8];
    int16_t ai[CYIO_MAX_ANALOG];
} cyio_process_t;

/* Input 的 flags */
#define CYIO_IN_ACTIVE          0x01U   /* 输出在执行控制器的值（RUN 且 Sync 正常） */
#define CYIO_IN_SAFE            0x02U   /* 输出处于安全状态 */
#define CYIO_IN_MODULE_FAULT    0x04U
#define CYIO_IN_CHANNEL_FAULT   0x08U
#define CYIO_IN_SYNC_LOST       0x10U
#define CYIO_IN_TIME_SYNCED     0x20U   /* 版本 2：卡件的时间已与控制器同步（最近 3 s 内收到有效的时间同步） */

/* Diag 的 state */
#define CYIO_DIAG_OK            0x01U
#define CYIO_DIAG_MODULE_FAULT  0x02U
#define CYIO_DIAG_CHANNEL_FAULT 0x04U
#define CYIO_DIAG_CONFIG        0x08U   /* 卡件自身配置问题（如参数存储不可写） */
#define CYIO_DIAG_SAFE          0x10U
#define CYIO_DIAG_SYNC_LOST     0x20U

typedef struct {
    uint8_t state;              /* CYIO_DIAG_* */
    uint16_t error;             /* 卡件自定义错误码，0 = 无 */
    uint16_t sync_losses;       /* Sync 超时次数（上电以来） */
    uint16_t can_errors;        /* CAN 错误计数（TEC + REC 的近似） */
    uint8_t n_ch;               /* 通道数 = DI + DO + AI + AO */
    uint8_t ch_fault[(2U * CYIO_MAX_DIGITAL + 2U * CYIO_MAX_ANALOG) / 8];   /* 每通道一位，顺序 DI DO AI AO */
} cyio_diag_t;

/* ExecuteCommand 的厂商命令（< 65500） */
#define CYIO_CMD_IDENTIFY       1U      /* 参数：无 */
#define CYIO_CMD_CLEAR_FAULTS   2U
#define CYIO_CMD_SET_GROUPS     3U      /* 参数：u32 组掩码 */
#define CYIO_CMD_SET_SAFE_MODE  4U      /* 参数：u8（0 清零，1 保持） */
#define CYIO_CMD_SET_SYNC_TIMEOUT 5U    /* 参数：u16 最小 Sync 超时（ms，50~10000）；默认 CYIO_DEFAULT_MIN_TIMEOUT */

/* 卡件 Sync 超时的默认下限：Windows 上的软 PLC（vmdpu）偶有几百毫秒的调度停顿；实时控制器可用 SET_SYNC_TIMEOUT 改小 */
#define CYIO_DEFAULT_MIN_TIMEOUT 500U

/* Read 服务的请求 */
#define CYIO_READ_INPUT         0U
#define CYIO_READ_DIAG          1U

/* ---------------------------------------------------------------- 编解码 */

static inline void cyio_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline uint16_t cyio_get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void cyio_put32(uint8_t *p, uint32_t v) { cyio_put16(p, (uint16_t)v); cyio_put16(p + 2, (uint16_t)(v >> 16)); }
static inline uint32_t cyio_get32(const uint8_t *p) { return (uint32_t)cyio_get16(p) | ((uint32_t)cyio_get16(p + 2) << 16); }

static inline int cyio_bit(const uint8_t *bits, unsigned i) { return (bits[i >> 3] >> (i & 7U)) & 1; }
static inline void cyio_set_bit(uint8_t *bits, unsigned i, int v)
{
    if (v)
        bits[i >> 3] = (uint8_t)(bits[i >> 3] | (1U << (i & 7U)));
    else
        bits[i >> 3] = (uint8_t)(bits[i >> 3] & ~(1U << (i & 7U)));
}

static inline size_t cyio_encode_sync(const cyio_sync_t *s, uint8_t *p)
{
    p[0] = s->mode;
    cyio_put16(p + 1, s->cycle);
    cyio_put16(p + 3, s->period_ms);
    p[5] = s->flags;
    p[6] = CYIO_VERSION;
    return CYIO_SYNC_SIZE;
}

static inline int cyio_decode_sync(const uint8_t *p, size_t n, cyio_sync_t *s)
{
    if (n < 6U)
        return -1;
    s->mode = p[0];
    s->cycle = cyio_get16(p + 1);
    s->period_ms = cyio_get16(p + 3);
    s->flags = p[5];
    s->version = n >= 7U ? p[6] : 0U;
    return 0;
}

/* ---------------------------------------------------------------- 时间同步（uavcan.time.Synchronization.1.0）
 * 载荷：uint56 previous_transmission_timestamp_microsecond（7 字节小端，单帧）= 主站上一条同步消息实际发出的时刻。
 * 两步法：从站记下每条同步消息到达的本地时刻；收到下一条（传输 ID 连续、间隔 < CYIO_TIME_MAX_GAP_US）时，
 *   偏差 = 消息里的时刻 − 上一条到达的本地时刻，主站时间 = 本地时间 + 偏差。值为 0 表示没有上一条，忽略。
 * 主站的时间基准由控制器决定（vmdpu / vmdpud 用单调时钟，微秒）：只用于卡件之间对齐，不是日历时间。 */
#define CYIO_TIME_SIZE          7U
#define CYIO_TIME_PERIOD_MS     1000U       /* 主站发送周期 */
#define CYIO_TIME_MAX_GAP_US    3000000U    /* 相邻两条超过这个间隔就不配对；从站超过这个时间没更新就算失去同步 */

static inline size_t cyio_encode_time(uint64_t prev_tx_us, uint8_t *p)
{
    unsigned i;
    for (i = 0; i < CYIO_TIME_SIZE; i++)
        p[i] = (uint8_t)(prev_tx_us >> (8U * i));
    return CYIO_TIME_SIZE;
}

static inline int cyio_decode_time(const uint8_t *p, size_t n, uint64_t *prev_tx_us)
{
    unsigned i;
    uint64_t v = 0;
    if (n < CYIO_TIME_SIZE)
        return -1;
    for (i = 0; i < CYIO_TIME_SIZE; i++)
        v |= (uint64_t)p[i] << (8U * i);
    *prev_tx_us = v;
    return 0;
}

static inline size_t cyio_encode_group(const cyio_group_t *g, uint8_t *p)
{
    cyio_put32(p, g->groups);
    p[4] = g->command;
    cyio_put16(p + 5, g->arg);
    return CYIO_GROUP_SIZE;
}

static inline int cyio_decode_group(const uint8_t *p, size_t n, cyio_group_t *g)
{
    if (n < 5U)
        return -1;
    g->groups = cyio_get32(p);
    g->command = p[4];
    g->arg = n >= 7U ? cyio_get16(p + 5) : 0U;
    return 0;
}

/* Output：u16 cycle，u8 flags，u8 n_do，DO 位（(n+7)/8 字节），u8 n_ao，n_ao × i16 */
static inline size_t cyio_encode_output(const cyio_process_t *o, uint8_t *p)
{
    size_t k = 0, nb = (o->n_do + 7U) / 8U;
    unsigned i;
    cyio_put16(p, o->cycle);
    p[2] = o->flags;
    p[3] = o->n_do;
    k = 4;
    memcpy(p + k, o->dout, nb);
    k += nb;
    p[k++] = o->n_ao;
    for (i = 0; i < o->n_ao; i++, k += 2)
        cyio_put16(p + k, (uint16_t)o->ao[i]);
    return k;
}

static inline int cyio_decode_output(const uint8_t *p, size_t n, cyio_process_t *o)
{
    size_t k, nb;
    unsigned i;
    if (n < 5U)
        return -1;
    o->cycle = cyio_get16(p);
    o->flags = p[2];
    o->n_do = p[3];
    nb = (o->n_do + 7U) / 8U;
    if (o->n_do > CYIO_MAX_DIGITAL || n < 4U + nb + 1U)
        return -1;
    memcpy(o->dout, p + 4, nb);
    k = 4U + nb;
    o->n_ao = p[k++];
    if (o->n_ao > CYIO_MAX_ANALOG || n < k + 2U * o->n_ao)
        return -1;
    for (i = 0; i < o->n_ao; i++, k += 2)
        o->ao[i] = (int16_t)cyio_get16(p + k);
    return 0;
}

/* Input：u16 cycle，u8 flags，u8 n_di，DI 位，u8 n_ai，n_ai × i16，u8 n_do，DO 回读位，u8 n_ao，n_ao × i16 */
static inline size_t cyio_encode_input(const cyio_process_t *in, uint8_t *p)
{
    size_t k;
    unsigned i;
    cyio_put16(p, in->cycle);
    p[2] = in->flags;
    p[3] = in->n_di;
    k = 4;
    memcpy(p + k, in->din, (in->n_di + 7U) / 8U);
    k += (in->n_di + 7U) / 8U;
    p[k++] = in->n_ai;
    for (i = 0; i < in->n_ai; i++, k += 2)
        cyio_put16(p + k, (uint16_t)in->ai[i]);
    p[k++] = in->n_do;
    memcpy(p + k, in->dout, (in->n_do + 7U) / 8U);
    k += (in->n_do + 7U) / 8U;
    p[k++] = in->n_ao;
    for (i = 0; i < in->n_ao; i++, k += 2)
        cyio_put16(p + k, (uint16_t)in->ao[i]);
    return k;
}

static inline int cyio_decode_input(const uint8_t *p, size_t n, cyio_process_t *in)
{
    size_t k = 4, nb;
    unsigned i;
    if (n < 4U)
        return -1;
    in->cycle = cyio_get16(p);
    in->flags = p[2];
    in->n_di = p[3];
    nb = (in->n_di + 7U) / 8U;
    if (in->n_di > CYIO_MAX_DIGITAL || n < k + nb + 1U)
        return -1;
    memcpy(in->din, p + k, nb);
    k += nb;
    in->n_ai = p[k++];
    if (in->n_ai > CYIO_MAX_ANALOG || n < k + 2U * in->n_ai + 1U)
        return -1;
    for (i = 0; i < in->n_ai; i++, k += 2)
        in->ai[i] = (int16_t)cyio_get16(p + k);
    in->n_do = p[k++];
    nb = (in->n_do + 7U) / 8U;
    if (in->n_do > CYIO_MAX_DIGITAL || n < k + nb + 1U)
        return -1;
    memcpy(in->dout, p + k, nb);
    k += nb;
    in->n_ao = p[k++];
    if (in->n_ao > CYIO_MAX_ANALOG || n < k + 2U * in->n_ao)
        return -1;
    for (i = 0; i < in->n_ao; i++, k += 2)
        in->ao[i] = (int16_t)cyio_get16(p + k);
    return 0;
}

/* Diag：u8 state，u16 error，u16 sync_losses，u16 can_errors，u8 n_ch，通道故障位 */
static inline size_t cyio_encode_diag(const cyio_diag_t *d, uint8_t *p)
{
    const size_t nb = (d->n_ch + 7U) / 8U;
    p[0] = d->state;
    cyio_put16(p + 1, d->error);
    cyio_put16(p + 3, d->sync_losses);
    cyio_put16(p + 5, d->can_errors);
    p[7] = d->n_ch;
    memcpy(p + 8, d->ch_fault, nb);
    return 8U + nb;
}

static inline int cyio_decode_diag(const uint8_t *p, size_t n, cyio_diag_t *d)
{
    size_t nb;
    if (n < 8U)
        return -1;
    d->state = p[0];
    d->error = cyio_get16(p + 1);
    d->sync_losses = cyio_get16(p + 3);
    d->can_errors = cyio_get16(p + 5);
    d->n_ch = p[7];
    nb = (d->n_ch + 7U) / 8U;
    if (nb > sizeof(d->ch_fault) || n < 8U + nb)
        return -1;
    memcpy(d->ch_fault, p + 8, nb);
    return 0;
}

/* Describe 应答：u8 version，u8 型号长度 + 型号，u8 n_di n_do n_ai n_ao，u32 groups，u8 safe_hold，u16 timeout_ms */
static inline size_t cyio_encode_describe(const cyio_describe_t *d, uint8_t *p)
{
    size_t len = strlen(d->model), k = 0;
    if (len > CYIO_MODEL_LEN - 1U)
        len = CYIO_MODEL_LEN - 1U;
    p[k++] = CYIO_VERSION;
    p[k++] = (uint8_t)len;
    memcpy(p + k, d->model, len);
    k += len;
    p[k++] = d->n_di;
    p[k++] = d->n_do;
    p[k++] = d->n_ai;
    p[k++] = d->n_ao;
    cyio_put32(p + k, d->groups);
    k += 4;
    p[k++] = d->safe_hold;
    cyio_put16(p + k, d->timeout_ms);
    return k + 2U;
}

static inline int cyio_decode_describe(const uint8_t *p, size_t n, cyio_describe_t *d)
{
    size_t len, k;
    if (n < 2U)
        return -1;
    len = p[1];
    if (len > CYIO_MODEL_LEN - 1U || n < 2U + len + 11U)
        return -1;
    d->version = p[0];
    memset(d->model, 0, sizeof(d->model));
    memcpy(d->model, p + 2, len);
    k = 2U + len;
    d->n_di = p[k++];
    d->n_do = p[k++];
    d->n_ai = p[k++];
    d->n_ao = p[k++];
    d->groups = cyio_get32(p + k);
    k += 4;
    d->safe_hold = p[k++];
    d->timeout_ms = cyio_get16(p + k);
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif /* DPUMW_CYIO_H */
