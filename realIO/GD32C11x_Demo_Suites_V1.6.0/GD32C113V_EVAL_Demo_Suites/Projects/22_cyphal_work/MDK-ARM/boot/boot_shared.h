#ifndef BOOT_SHARED_H
#define BOOT_SHARED_H

/*
 * app 与 bootloader 共用的定义（GD32C113CB：128 KB Flash，32 KB RAM）
 *
 *   0x08000000  31 KB  bootloader
 *   0x08007C00   1 KB  镜像信息页（boot_meta_t）
 *   0x08008000  96 KB  app（向量表在开头）
 *   0x20000000  32 KB - 256  RAM（两个工程的 IRAM 都只到 0x20007F00）
 *   0x20007F00  256 B  交接区（boot_handoff_t）：复位后保留，两边的 C 运行库都不初始化它
 *
 * 升级（Cyphal 标准服务）：
 *   1. 上位机向 app 发 uavcan.node.ExecuteCommand（435），命令 BEGIN_SOFTWARE_UPDATE（65533），参数为文件路径；
 *      发请求的节点就是文件服务器。
 *   2. app 应答 SUCCESS，把请求写进交接区，复位。
 *   3. bootloader 把镜像信息页标记为 PENDING，擦除 app 区，用 uavcan.file.Read（408）向服务器分块读取并写入，
 *      读到文件尾后算 CRC32，写 VALID，复位；复位后校验通过就跳到 app。
 *   断电 / 失败：镜像信息页停在 PENDING，bootloader 留在升级模式（心跳 mode = SOFTWARE_UPDATE），
 *   可以直接对 bootloader 再发 ExecuteCommand 重新升级。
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

/* 镜像信息页的状态字（Flash 只能 1→0，所以状态按 FFFFFFFF → PENDING → VALID 单向变化，擦除后重来） */
#define BOOT_META_ERASED      0xFFFFFFFFU          /* 从没通过 bootloader 升级过：J-Link 直接烧的 app */
#define BOOT_META_PENDING     0x50454E44U          /* "PEND"：升级进行中，app 区不完整 */
#define BOOT_META_VALID       0x56414C44U          /* "VALD"：写完并校验过 */

typedef struct {
    uint32_t state;           /* BOOT_META_* */
    uint32_t size;            /* 镜像字节数 */
    uint32_t crc32;           /* 镜像 CRC-32（IEEE，与 zlib 相同） */
    uint32_t state_check;     /* ~state，防止半写 */
} boot_meta_t;

#define BOOT_HANDOFF_MAGIC    0x4359424CU          /* "CYBL" */
#define BOOT_PATH_MAX         112U

typedef struct {
    uint32_t magic;
    uint8_t node_id;          /* app 当前的节点 ID，bootloader 沿用 */
    uint8_t server_node_id;   /* 文件服务器 = 发 ExecuteCommand 的节点 */
    uint8_t path_len;
    uint8_t reserved;
    char path[BOOT_PATH_MAX];
    uint32_t check;           /* 以上字段的 CRC-32 */
} boot_handoff_t;

#define BOOT_HANDOFF ((volatile boot_handoff_t *)BOOT_HANDOFF_ADDR)

/* Cyphal 端口与常量 */
#define BOOT_SVC_EXECUTE_COMMAND  435U
#define BOOT_SVC_FILE_READ        408U
#define BOOT_CMD_RESTART          65535U
#define BOOT_CMD_BEGIN_UPDATE     65533U
#define BOOT_CMD_STATUS_SUCCESS       0U
#define BOOT_CMD_STATUS_FAILURE       1U
#define BOOT_CMD_STATUS_BAD_COMMAND   3U
#define BOOT_CMD_STATUS_BAD_PARAMETER 4U
#define BOOT_CMD_STATUS_BAD_STATE     5U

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
