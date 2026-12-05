#ifndef BOOT_SHARED_H
#define BOOT_SHARED_H

/*
 * app 与 bootloader 共用的定义（GD32C113CB：128 KB Flash，32 KB RAM）
 * 与 22_cyphal_work 保持完全一致的 Flash / RAM 分区布局：
 *
 *   0x08000000  31 KB  bootloader（CANopen CiA 302-3 SDO 升级）
 *   0x08007C00   1 KB  镜像信息页（boot_meta_t）
 *   0x08008000  96 KB  app（Release 版链接在这里，向量表在开头）
 *   0x20000000  32 KB - 256  RAM（Release 与 Bootloader 的 IRAM 都只到 0x20007F00）
 *   0x20007F00  256 B  交接区（boot_handoff_t）：复位后保留，两边的 C 运行库都不初始化它
 *
 * Debug 版（FW_RELEASE=0）直接链接到 0x08000000（128 KB），不需要 bootloader，不支持 OTA。
 *
 * CANopen OTA 升级流程（CiA 302-3 标准对象 0x1F50 / 0x1F51 / 0x1F56 / 0x1F57）：
 *   1. 上位机通过 SDO 写 app 的 0x1F51:01 = 0x00（Stop）或 0x80（Enter BL）。
 *   2. app 应答 SDO 成功，把当前节点 ID 和升级请求写入交接区，延时 200 ms 复位。
 *   3. bootloader 接管总线（沿用节点 ID，心跳 PRE-OPERATIONAL，0x1008 = "GD32C113_CANOPEN_BL"）：
 *      - 可选：写 0x1F51:01 = 3（Clear）擦除 app 区；也可直接写 0x1F50:01（首块校验向量表通过后自动擦除，
 *        传错文件不会毁掉旧 app）。
 *      - 通过 SDO 分段/块传输写 0x1F50:01（Program Data Domain）发送 app.bin。
 *      - 写 0x1F51:01 = 1（Start）：校验整包 CRC32，写入 VALID 元数据，200 ms 后复位跳转新 app。
 *   4. 断电 / 失败：若已擦除则元数据停在 PENDING，重启后自动留在 bootloader 等待重新下载。
 */
#include <stdint.h>

#define BOOT_FLASH_BASE       0x08000000U
#define BOOT_META_ADDR        0x08007C00U
#define BOOT_APP_BASE         0x08008000U
#define BOOT_APP_MAX          0x00018000U          /* 96 KB */
#define BOOT_FLASH_PAGE       0x400U               /* GD32C11x 页大小 1 KB */
#define BOOT_RAM_BASE         0x20000000U
#define BOOT_RAM_APP_END      0x20007F00U          /* 栈顶上限：交接区之前 */
#define BOOT_HANDOFF_ADDR     0x20007F00U

/* 镜像信息页的状态字（与 22_cyphal_work 一致） */
#define BOOT_META_ERASED      0xFFFFFFFFU          /* 从没通过 bootloader 升级过：J-Link 直接烧的 app */
#define BOOT_META_PENDING     0x50454E44U          /* "PEND"：升级进行中，app 区不完整 */
#define BOOT_META_VALID       0x56414C44U          /* "VALD"：写完并校验过 */

typedef struct {
    uint32_t state;           /* BOOT_META_* */
    uint32_t size;            /* 镜像字节数 */
    uint32_t crc32;           /* 镜像 CRC-32（IEEE，与 zlib 相同） */
    uint32_t state_check;     /* ~state，防止半写 */
} boot_meta_t;

#define BOOT_HANDOFF_MAGIC    0x434F424CU          /* "COBL" */

#define BOOT_REASON_NONE      0U
#define BOOT_REASON_OTA       1U                   /* app 请求进入 bootloader 进行 OTA */

typedef struct {
    uint32_t magic;
    uint8_t node_id;          /* app 当前的 CANopen 节点 ID（1..127），bootloader 沿用 */
    uint8_t reason;           /* BOOT_REASON_* */
    uint8_t reserved[2];
    uint32_t check;           /* 以上字段的 CRC-32 */
} boot_handoff_t;

#define BOOT_HANDOFF ((volatile boot_handoff_t *)BOOT_HANDOFF_ADDR)

/* CiA 302-3 Program Control (0x1F51:01) 命令值 */
#define CO_OTA_CTRL_STOP      0x00U   /* App 中：停止应用进入 Bootloader；BL 中：中止当前下载 */
#define CO_OTA_CTRL_START     0x01U   /* BL 中：校验新固件并启动 App */
#define CO_OTA_CTRL_RESET     0x02U   /* 复位节点 */
#define CO_OTA_CTRL_CLEAR     0x03U   /* BL 中：标记 PENDING 并擦除 App 区 */
#define CO_OTA_CTRL_ENTER_BL  0x80U   /* App 中：显式进入 Bootloader（同 STOP） */

/* CiA 302-3 Flash Status Identification (0x1F57:01) 状态/错误码 */
#define CO_OTA_ST_OK            0x00000000U /* 就绪 / 成功 */
#define CO_OTA_ST_IN_PROGRESS   0x00000001U /* 正在接收写入 */
#define CO_OTA_ST_NO_VALID_PROG 0x00000002U /* 无有效固件 */
#define CO_OTA_ST_BAD_VECTORS   0x00000003U /* 向量表非法（非本板 0x08008000 Release 固件） */
#define CO_OTA_ST_TOO_BIG       0x00000004U /* 超过 96 KB 上限 */
#define CO_OTA_ST_FLASH_ERR     0x00000005U /* Flash 擦除或编程失败 */
#define CO_OTA_ST_CRC_ERR       0x00000006U /* 整包校验失败 */
#define CO_OTA_ST_UNSUPPORTED   0x00000007U /* Debug 版本无 Bootloader，不支持 OTA */

/* CRC-32（IEEE 802.3，反射，初值 / 结果异或 0xFFFFFFFF），可以分段累加：crc = boot_crc32(crc, p, n)，初值传 0 */
static __inline uint32_t boot_crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    uint32_t i;
    int b;
    crc = ~crc;
    for (i = 0U; i < n; i++)
    {
        crc ^= p[i];
        for (b = 0; b < 8; b++)
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
    }
    return ~crc;
}

#endif
