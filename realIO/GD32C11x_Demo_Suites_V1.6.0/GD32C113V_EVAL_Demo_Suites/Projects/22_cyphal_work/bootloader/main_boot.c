/*
 * GD32C113 IO 板 bootloader：Cyphal/CAN（CAN0 + CAN1 冗余，经典 CAN 1 Mbit/s），标准服务升级。
 *
 *   上电：交接区有升级请求          → 升级
 *         镜像信息页 PENDING / 损坏  → 留在 bootloader 等待（心跳 mode = SOFTWARE_UPDATE，health = WARNING）
 *         否则 app 向量表合理        → 跳到 app（VALID 时先校验 CRC；CRC 不符说明 app 被调试器直接改写过，也跳）
 *   bootloader 中：
 *     7509 Heartbeat（1 s）mode = SOFTWARE_UPDATE；厂商状态 = 升级进度 %（0~100），失败时为 0x80 | 错误码
 *     430  GetInfo：名称与 app 相同，软件版本 0.0；app 有效时带 software_image_crc
 *     435  ExecuteCommand：BEGIN_SOFTWARE_UPDATE（参数 = 路径，请求方 = 文件服务器）、RESTART
 *     408  file.Read 客户端：每次 256 字节，超时 500 ms，重试 8 次
 *   LED9（PB1）：等待时慢闪，升级时每块翻转；LED10（PB2）：CAN 活动
 */
#include "gd32c11x.h"
#include "systick.h"
#include "bsp_can.h"
#include "boot_shared.h"

#include "canard.h"
#include "o1heap.h"

#include <string.h>

#define BL_NAME             "org.claude.gd32c113.io"
#define CHUNK               256U
#define READ_TIMEOUT_US     500000U
#define READ_RETRIES        8U
#define IFACES              0x03U
#define UID_BASE_ADDR       0x1FFFF7E8U
#define SERVICE_GET_INFO_ID 430U

enum { ERR_NONE = 0, ERR_TIMEOUT = 1, ERR_SERVER = 2, ERR_IMAGE = 3, ERR_FLASH = 4, ERR_TOO_BIG = 5 };

static uint8_t heap_arena[6U * 1024U] __attribute__((aligned(O1HEAP_ALIGNMENT)));
static O1HeapInstance *heap;
static canard_t canard;
static canard_subscription_t sub_exec, sub_info, sub_read;

/* 升级状态 */
static struct {
    uint8_t active;
    uint8_t server;
    uint8_t path_len;
    char path[BOOT_PATH_MAX];
    uint32_t offset;
    uint8_t retries;
    uint8_t waiting;           /* 已发 file.Read，等应答 */
    uint8_t tid;               /* 当前请求的传输 ID */
    uint64_t deadline;
    uint8_t error;             /* ERR_*（最近一次失败） */
    uint8_t erased;            /* 已擦除 app 区（第一块校验通过之后） */
} up;

/* file.Read 应答（回调里拷进来，主循环处理） */
static uint8_t rsp_buf[CHUNK];
static volatile uint16_t rsp_len;
static volatile uint16_t rsp_error;
static volatile uint8_t rsp_ready;

/* 回调里记下、主循环里应答的请求 */
static struct { uint8_t pending, client, tid; } pend_info;
static struct { uint8_t pending, client, tid, status; uint16_t command; } pend_exec;

static uint8_t tid_heartbeat, tid_read;
static uint64_t reset_at;      /* 非 0：到时间复位（让应答先发出去） */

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
    const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE_ADDR;   /* 只能按字读 */
    uint32_t i;
    for (i = 0U; i < 3U; i++)
    {
        const uint32_t w = uid[i];
        out[4U * i] = (uint8_t)w;
        out[4U * i + 1U] = (uint8_t)(w >> 8);
        out[4U * i + 2U] = (uint8_t)(w >> 16);
        out[4U * i + 3U] = (uint8_t)(w >> 24);
    }
}

static void led_run_toggle(void)
{
    GPIO_OCTL(GPIOB) ^= GPIO_PIN_1;
}

/* ---------------------------------------------------------------- 镜像检查、跳转 */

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
        && meta()->size > 0U && meta()->size <= BOOT_APP_MAX;
}

/* 1 = 可以跳到 app */
static int app_bootable(void)
{
    const uint32_t *v = (const uint32_t *)BOOT_APP_BASE;
    const uint32_t state = meta()->state;
    if (!vectors_ok(v[0], v[1]))
        return 0;
    if (state == BOOT_META_ERASED)
        return 1;                     /* 没走过 bootloader：调试器直接烧的 app */
    if (!meta_valid())
        return 0;                     /* PENDING 或者半写：升级没完成 */
    /* CRC 不符：app 在上次升级之后被调试器改写过，向量表合理就照样启动 */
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

/* ---------------------------------------------------------------- Flash */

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

static int flash_write(uint32_t addr, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    for (i = 0U; i < n; i += 4U)
    {
        uint32_t w = 0xFFFFFFFFU;
        uint32_t k;
        for (k = 0U; k < 4U && i + k < n; k++)
        {
            w &= ~(0xFFU << (8U * k));
            w |= (uint32_t)p[i + k] << (8U * k);
        }
        fmc_flag_clear(FMC_FLAG_END | FMC_FLAG_WPERR | FMC_FLAG_PGERR | FMC_FLAG_PGAERR);
        if (fmc_word_program(addr + i, w) != FMC_READY || REG32(addr + i) != w)
            return -1;
    }
    return 0;
}

static int meta_write(uint32_t state, uint32_t size, uint32_t crc)
{
    int r;
    fmc_unlock();
    r = flash_erase_range(BOOT_META_ADDR, BOOT_FLASH_PAGE);
    if (r == 0 && state != BOOT_META_ERASED)
    {
        /* 先写长度、CRC，最后写状态字：状态字一旦有效，前面的内容已经在了 */
        const uint32_t body[2] = {size, crc};
        const uint32_t tail[2] = {state, ~state};
        r = flash_write(BOOT_META_ADDR + 4U, (const uint8_t *)body, 8U);
        if (r == 0)
            r = flash_write(BOOT_META_ADDR + 12U, (const uint8_t *)&tail[1], 4U);
        if (r == 0)
            r = flash_write(BOOT_META_ADDR, (const uint8_t *)&tail[0], 4U);
    }
    fmc_lock();
    return r;
}

/* ---------------------------------------------------------------- libcanard 平台 */

static void *mem_alloc(canard_mem_t m, size_t size)
{
    (void)m;
    return o1heapAllocate(heap, size);
}

static void mem_free(canard_mem_t m, size_t size, void *ptr)
{
    (void)m;
    (void)size;
    o1heapFree(heap, ptr);
}

static const canard_mem_vtable_t mem_vtable = {mem_free, mem_alloc};

static canard_us_t cb_now(const canard_t *self)
{
    (void)self;
    return (canard_us_t)micros64();
}

static bool cb_tx(canard_t *self, void *user_context, canard_us_t deadline, uint_least8_t iface_index, bool fd,
                  uint32_t extended_can_id, canard_bytes_t can_data)
{
    (void)self;
    (void)user_context;
    (void)deadline;
    (void)fd;
    if (can_data.size > 8U)
        return true;
    if (!bsp_can_send(iface_index, extended_can_id, (const uint8_t *)can_data.data, (uint8_t)can_data.size))
        return !bsp_can_alive(iface_index, micros64());   /* 没接的那一路直接丢，不堵另一路 */
    GPIO_BC(GPIOB) = GPIO_PIN_2;
    return true;
}

static const canard_vtable_t canard_vtable = {cb_now, cb_tx, NULL};

static void free_payload(canard_payload_t payload)
{
    if (payload.origin.data != NULL)
    {
        canard_mem_t m;
        m.vtable = &mem_vtable;
        m.context = NULL;
        mem_free(m, payload.origin.size, payload.origin.data);
    }
}

static canard_bytes_chain_t chain(const void *data, size_t size)
{
    canard_bytes_chain_t c;
    c.bytes.size = size;
    c.bytes.data = data;
    c.next = NULL;
    return c;
}

/* ---------------------------------------------------------------- 服务 */

static void on_exec(canard_subscription_t *self, canard_us_t ts, canard_prio_t prio, uint_least8_t src,
                    uint_least8_t tid, canard_payload_t payload)
{
    const uint8_t *p = (const uint8_t *)payload.view.data;
    const size_t n = payload.view.size;
    (void)self;
    (void)ts;
    (void)prio;
    if (!pend_exec.pending && n >= 3U)
    {
        /* uavcan.node.ExecuteCommand.1.1：uint16 command，uint8[<=255] parameter */
        const uint16_t cmd = (uint16_t)(p[0] | (p[1] << 8));
        const uint8_t plen = p[2];
        pend_exec.pending = 1U;
        pend_exec.client = src;
        pend_exec.tid = tid;
        pend_exec.command = cmd;
        if (cmd == BOOT_CMD_BEGIN_UPDATE)
        {
            if (plen == 0U || plen > BOOT_PATH_MAX || n < 3U + plen)
            {
                pend_exec.status = BOOT_CMD_STATUS_BAD_PARAMETER;
            }
            else if (up.active)
            {
                pend_exec.status = BOOT_CMD_STATUS_BAD_STATE;
            }
            else
            {
                up.server = src;
                up.path_len = plen;
                memcpy(up.path, &p[3], plen);
                pend_exec.status = BOOT_CMD_STATUS_SUCCESS;
            }
        }
        else if (cmd == BOOT_CMD_RESTART)
        {
            pend_exec.status = BOOT_CMD_STATUS_SUCCESS;
        }
        else
        {
            pend_exec.status = BOOT_CMD_STATUS_BAD_COMMAND;
        }
    }
    free_payload(payload);
}

static void on_info(canard_subscription_t *self, canard_us_t ts, canard_prio_t prio, uint_least8_t src,
                    uint_least8_t tid, canard_payload_t payload)
{
    (void)self;
    (void)ts;
    (void)prio;
    pend_info.pending = 1U;
    pend_info.client = src;
    pend_info.tid = tid;
    free_payload(payload);
}

static void on_read(canard_subscription_t *self, canard_us_t ts, canard_prio_t prio, uint_least8_t src,
                    uint_least8_t tid, canard_payload_t payload)
{
    const uint8_t *p = (const uint8_t *)payload.view.data;
    const size_t n = payload.view.size;
    (void)self;
    (void)ts;
    (void)prio;
    /* uavcan.file.Read.1.1 应答：uavcan.file.Error.1.0（uint16），Unstructured（uint16 长度 + 数据） */
    if (up.waiting && src == up.server && tid == up.tid && n >= 4U)
    {
        uint16_t len = (uint16_t)(p[2] | (p[3] << 8));
        if (len > CHUNK || 4U + len > n)
            len = 0xFFFFU;            /* 格式不对：当作服务器错误 */
        rsp_error = (uint16_t)(p[0] | (p[1] << 8));
        if (len != 0xFFFFU)
            memcpy(rsp_buf, &p[4], len);
        rsp_len = len;
        rsp_ready = 1U;
    }
    free_payload(payload);
}

static const canard_subscription_vtable_t vt_exec = {on_exec};
static const canard_subscription_vtable_t vt_info = {on_info};
static const canard_subscription_vtable_t vt_read = {on_read};

static void respond_info(uint64_t now)
{
    static const char name[] = BL_NAME;
    uint8_t buf[2 + 2 + 2 + 8 + 16 + 1 + sizeof(name) + 1 + 8 + 1];
    size_t n = 0U;
    buf[n++] = 1U;                 /* protocol 1.0 */
    buf[n++] = 0U;
    buf[n++] = 1U;                 /* hardware 1.0 */
    buf[n++] = 0U;
    buf[n++] = 0U;                 /* software 0.0：bootloader */
    buf[n++] = 0U;
    memset(&buf[n], 0, 8);
    n += 8U;
    memset(&buf[n], 0, 16);
    read_uid(&buf[n]);
    n += 16U;
    buf[n++] = (uint8_t)(sizeof(name) - 1U);
    memcpy(&buf[n], name, sizeof(name) - 1U);
    n += sizeof(name) - 1U;
    if (meta_valid())
    {
        const uint32_t crc = meta()->crc32;
        buf[n++] = 1U;             /* software_image_crc：uint64[<=1] */
        buf[n++] = (uint8_t)crc;
        buf[n++] = (uint8_t)(crc >> 8);
        buf[n++] = (uint8_t)(crc >> 16);
        buf[n++] = (uint8_t)(crc >> 24);
        memset(&buf[n], 0, 4);
        n += 4U;
    }
    else
    {
        buf[n++] = 0U;
    }
    buf[n++] = 0U;                 /* certificate_of_authenticity */
    (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal, SERVICE_GET_INFO_ID,
                         pend_info.client, pend_info.tid, chain(buf, n), NULL);
}

/* ---------------------------------------------------------------- 升级 */

static void send_read(uint64_t now)
{
    uint8_t buf[5 + 1 + BOOT_PATH_MAX];
    const uint32_t off = up.offset;
    buf[0] = (uint8_t)off;         /* uint40 offset */
    buf[1] = (uint8_t)(off >> 8);
    buf[2] = (uint8_t)(off >> 16);
    buf[3] = (uint8_t)(off >> 24);
    buf[4] = 0U;
    buf[5] = up.path_len;          /* uavcan.file.Path.2.0 */
    memcpy(&buf[6], up.path, up.path_len);
    up.tid = tid_read++ & 0x1FU;
    rsp_ready = 0U;
    up.waiting = 1U;
    up.deadline = now + READ_TIMEOUT_US;
    (void)canard_request(&canard, (canard_us_t)(now + READ_TIMEOUT_US), canard_prio_high, BOOT_SVC_FILE_READ,
                         up.server, up.tid, chain(buf, 6U + up.path_len), NULL);
}

static void update_fail(uint8_t err)
{
    up.active = 0U;
    up.waiting = 0U;
    up.error = err;
    /* 还没擦除 app 区（文件不对、不存在、服务器不应答）：旧 app 完好，报 2 s 错误后回到旧 app */
    if (!up.erased && app_bootable())
        reset_at = micros64() + 2000000U;
}

/* 标记“升级中”，擦除 app 区：从这里起断电，重启后都会留在 bootloader */
static int update_erase(void)
{
    int r;
    if (meta_write(BOOT_META_PENDING, 0U, 0U) != 0)
        return -1;
    fmc_unlock();
    r = flash_erase_range(BOOT_APP_BASE, BOOT_APP_MAX);
    fmc_lock();
    up.erased = 1U;
    return r;
}

static void update_start(uint64_t now)
{
    up.active = 1U;
    up.erased = 0U;
    up.offset = 0U;
    up.retries = 0U;
    up.error = ERR_NONE;
    reset_at = 0U;
    /* 先读第一块、确认是本板 app 再擦除，选错文件不会毁掉旧 app */
    send_read(now);
}

static void update_finish(void)
{
    const uint32_t size = up.offset;
    const uint32_t crc = boot_crc32(0U, (const uint8_t *)BOOT_APP_BASE, size);
    if (meta_write(BOOT_META_VALID, size, crc) != 0)
    {
        update_fail(ERR_FLASH);
        return;
    }
    up.active = 0U;
    reset_at = micros64() + 200000U;   /* 最后一个心跳 / 应答发出去后复位，复位后跳到新 app */
}

static void update_poll(uint64_t now)
{
    uint16_t len;
    if (!up.active || !up.waiting)
        return;
    if (!rsp_ready)
    {
        if (now >= up.deadline)
        {
            up.waiting = 0U;
            if (++up.retries > READ_RETRIES)
                update_fail(ERR_TIMEOUT);
            else
                send_read(now);
        }
        return;
    }
    up.waiting = 0U;
    rsp_ready = 0U;
    len = rsp_len;
    if (rsp_error != 0U || len == 0xFFFFU)
    {
        update_fail(ERR_SERVER);
        return;
    }
    if (up.offset == 0U)
    {
        /* 第一块：必须是本板 app（向量表指向 app 区、栈在 RAM 里） */
        uint32_t sp, pc;
        if (len < 8U)
        {
            update_fail(ERR_IMAGE);
            return;
        }
        memcpy(&sp, &rsp_buf[0], 4);
        memcpy(&pc, &rsp_buf[4], 4);
        if (!vectors_ok(sp, pc))
        {
            update_fail(ERR_IMAGE);
            return;
        }
        if (update_erase() != 0)
        {
            update_fail(ERR_FLASH);
            return;
        }
    }
    if (up.offset + len > BOOT_APP_MAX)
    {
        update_fail(ERR_TOO_BIG);
        return;
    }
    if (len > 0U)
    {
        int r;
        fmc_unlock();
        r = flash_write(BOOT_APP_BASE + up.offset, rsp_buf, len);
        fmc_lock();
        if (r != 0)
        {
            update_fail(ERR_FLASH);
            return;
        }
        up.offset += len;
        led_run_toggle();
    }
    up.retries = 0U;
    if (len < CHUNK)
    {
        if (up.offset == 0U)
            update_fail(ERR_IMAGE);   /* 空文件 */
        else
            update_finish();
        return;
    }
    send_read(now);
}

/* ---------------------------------------------------------------- 心跳、主循环 */

static void publish_heartbeat(uint64_t now)
{
    uint8_t buf[7];
    const uint32_t up_s = (uint32_t)(now / 1000000U);
    buf[0] = (uint8_t)up_s;
    buf[1] = (uint8_t)(up_s >> 8);
    buf[2] = (uint8_t)(up_s >> 16);
    buf[3] = (uint8_t)(up_s >> 24);
    buf[4] = up.error ? 3U : (up.active ? 0U : 1U);   /* WARNING / NOMINAL / ADVISORY（等待升级） */
    buf[5] = 3U;                                        /* SOFTWARE_UPDATE */
    if (up.error)
        buf[6] = (uint8_t)(0x80U | up.error);
    else if (up.active)
        buf[6] = (uint8_t)((uint64_t)up.offset * 100U / BOOT_APP_MAX);
    else
        buf[6] = 0U;
    (void)canard_publish_13b(&canard, (canard_us_t)(now + 1000000U), IFACES, canard_prio_nominal, 7509U,
                             tid_heartbeat++, chain(buf, sizeof(buf)), NULL);
}

static uint_least8_t tx_ready(uint64_t now)
{
    uint_least8_t bits = 0U;
    uint8_t i;
    for (i = 0U; i < 2U; i++)
    {
        if (bsp_can_tx_free(i) || !bsp_can_alive(i, now))
            bits |= (uint_least8_t)(1U << i);
    }
    return bits;
}

static int take_handoff(void)
{
    volatile boot_handoff_t *h = BOOT_HANDOFF;
    boot_handoff_t copy;
    int ok;
    memcpy(&copy, (const void *)h, sizeof(copy));
    h->magic = 0U;                 /* 只用一次 */
    ok = copy.magic == BOOT_HANDOFF_MAGIC && copy.path_len > 0U && copy.path_len <= BOOT_PATH_MAX
        && copy.check == boot_crc32(0U, (const uint8_t *)&copy, (uint32_t)((const uint8_t *)&copy.check - (const uint8_t *)&copy));
    if (!ok)
        return 0;
    up.server = copy.server_node_id;
    up.path_len = copy.path_len;
    memcpy(up.path, copy.path, copy.path_len);
    return copy.node_id < 128U ? copy.node_id : 0;
}

int main(void)
{
    uint8_t uid[12];
    uint64_t seed, next_hb = 0U, next_blink = 0U;
    int handoff_node;
    canard_mem_t mem;
    canard_mem_set_t ms;
    uint8_t node_id;

    /* 没有升级请求、app 可启动：什么外设都不碰，直接跳 */
    if (BOOT_HANDOFF->magic != BOOT_HANDOFF_MAGIC && app_bootable())
        jump_to_app();

    nvic_priority_group_set(NVIC_PRIGROUP_PRE4_SUB0);
    dwt_init();
    rcu_periph_clock_enable(RCU_GPIOB);
    GPIO_BOP(GPIOB) = GPIO_PIN_1 | GPIO_PIN_2;                 /* LED 灭（低电平亮） */
    gpio_init(GPIOB, GPIO_MODE_OUT_PP, GPIO_OSPEED_2MHZ, GPIO_PIN_1 | GPIO_PIN_2);
    bsp_can_init();

    read_uid(uid);
    memcpy(&seed, uid, 8);
    heap = o1heapInit(heap_arena, sizeof(heap_arena));
    mem.vtable = &mem_vtable;
    mem.context = NULL;
    ms.tx_transfer = mem;
    ms.tx_frame = mem;
    ms.rx_session = mem;
    ms.rx_payload = mem;
    ms.rx_filters = mem;
    (void)canard_new(&canard, &canard_vtable, ms, IFACES, 64U, seed, 0U);
    canard.tx.fd = false;

    handoff_node = take_handoff();
    node_id = handoff_node ? (uint8_t)handoff_node : (uint8_t)(20U + crc16_ccitt(uid, 12U) % 100U);
    (void)canard_set_node_id(&canard, node_id);
    (void)canard_subscribe_request(&canard, &sub_exec, BOOT_SVC_EXECUTE_COMMAND, 300U,
                                   CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_exec);
    (void)canard_subscribe_request(&canard, &sub_info, SERVICE_GET_INFO_ID, 0U,
                                   CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_info);
    (void)canard_subscribe_response(&canard, &sub_read, BOOT_SVC_FILE_READ, 300U, &vt_read);

    if (up.path_len != 0U)
        update_start(micros64());                              /* app 转来的升级请求 */

    for (;;)
    {
        bsp_can_frame_t f;
        const uint64_t now = micros64();

        while (bsp_can_recv(&f))
        {
            canard_bytes_t d;
            if (!f.ext || f.rtr)
                continue;
            d.size = f.len;
            d.data = f.data;
            (void)canard_ingest_frame(&canard, (canard_us_t)now, f.iface, f.id, d);
        }

        if (pend_exec.pending)
        {
            const uint8_t st = pend_exec.status;
            (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal,
                                 BOOT_SVC_EXECUTE_COMMAND, pend_exec.client, pend_exec.tid, chain(&st, 1U), NULL);
            pend_exec.pending = 0U;
            if (st == BOOT_CMD_STATUS_SUCCESS)
            {
                if (pend_exec.command == BOOT_CMD_RESTART)
                    reset_at = now + 200000U;
                else
                    update_start(now);
            }
        }
        if (pend_info.pending)
        {
            respond_info(now);
            pend_info.pending = 0U;
        }

        update_poll(now);

        if (now >= next_hb)
        {
            next_hb = now + 1000000U;
            publish_heartbeat(now);
        }
        if (!up.active && now >= next_blink)
        {
            next_blink = now + 500000U;
            led_run_toggle();
        }
        bsp_can_poll(now);
        canard_poll(&canard, tx_ready(now));
        GPIO_BOP(GPIOB) = GPIO_PIN_2;

        if (reset_at != 0U && now >= reset_at)
            NVIC_SystemReset();
    }
}
