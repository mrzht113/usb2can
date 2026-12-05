/*
 * CANopenNode v4 目标平台配置（GD32C113CBT6 CANopen 主站，App 与 Bootloader 共用）
 * 协议栈运行在单任务/主循环中，基于 bsp_can（CAN0 + CAN1 经典 CAN 1 Mbit/s）。
 */
#ifndef CO_DRIVER_TARGET_H
#define CO_DRIVER_TARGET_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CO_USE_GLOBALS                          /* 静态内存分配，不依赖 malloc */

#ifdef BOOTLOADER_BUILD
/* Bootloader：仅保留 NMT/心跳 + SDO 服务器（分段 + 块传输），节省 Flash */
#define CO_CONFIG_NMT           (0)
#define CO_CONFIG_HB_CONS       (0)
#define CO_CONFIG_NODE_GUARDING (0)
#define CO_CONFIG_EM            (0)
#define CO_CONFIG_SDO_SRV       (CO_CONFIG_SDO_SRV_SEGMENTED | CO_CONFIG_SDO_SRV_BLOCK)
#define CO_CONFIG_SDO_SRV_BUFFER_SIZE 1024
#define CO_CONFIG_CRC16         (CO_CONFIG_CRC16_ENABLE)
#define CO_CONFIG_SDO_CLI       (0)
#define CO_CONFIG_TIME          (0)
#define CO_CONFIG_SYNC          (0)
#define CO_CONFIG_PDO           (0)
#define CO_CONFIG_STORAGE       (0)
#define CO_CONFIG_LEDS          (0)
#define CO_CONFIG_GFC           (0)
#define CO_CONFIG_SRDO          (0)
#define CO_CONFIG_LSS           (0)
#define CO_CONFIG_GTW           (0)
#define CO_CONFIG_TRACE         (0)
#define CO_CONFIG_FIFO          (0)
#else
/* Master App：NMT Master + 心跳 + EMCY 消费/生产 + SDO Client/Server + SYNC 生产 */
#define CO_CONFIG_NMT           (CO_CONFIG_NMT_CALLBACK_CHANGE | CO_CONFIG_NMT_MASTER)
#define CO_CONFIG_HB_CONS       (0)
#define CO_CONFIG_NODE_GUARDING (0)
#define CO_CONFIG_EM            (CO_CONFIG_EM_PRODUCER | CO_CONFIG_EM_CONSUMER)
#define CO_CONFIG_SDO_SRV       (CO_CONFIG_SDO_SRV_SEGMENTED)
#define CO_CONFIG_SDO_SRV_BUFFER_SIZE 64
#define CO_CONFIG_SDO_CLI       (CO_CONFIG_SDO_CLI_ENABLE | CO_CONFIG_SDO_CLI_SEGMENTED)
#define CO_CONFIG_SDO_CLI_BUFFER_SIZE 64
#define CO_CONFIG_FIFO          (CO_CONFIG_FIFO_ENABLE)
#define CO_CONFIG_TIME          (0)
#define CO_CONFIG_SYNC          (CO_CONFIG_SYNC_ENABLE | CO_CONFIG_SYNC_PRODUCER)
#define CO_CONFIG_PDO           (0)             /* 主站动态收发多从站 RPDO1/TPDO1，不限死静态映射 */
#define CO_CONFIG_STORAGE       (0)
#define CO_CONFIG_LEDS          (0)
#define CO_CONFIG_GFC           (0)
#define CO_CONFIG_SRDO          (0)
#define CO_CONFIG_LSS           (0)
#define CO_CONFIG_GTW           (0)
#define CO_CONFIG_TRACE         (0)
#endif

/* Cortex-M4 小端 */
#define CO_LITTLE_ENDIAN
#define CO_SWAP_16(x) x
#define CO_SWAP_32(x) x
#define CO_SWAP_64(x) x
typedef uint_fast8_t bool_t;
typedef float float32_t;
typedef double float64_t;

/* 传入 CANrx 回调的接收帧结构 */
typedef struct
{
    uint16_t ident;       /* 11-bit 标准 ID */
    uint8_t dlc;
    uint8_t data[8];
} CO_CANrxMsg_t;

#define CO_CANrxMsg_readIdent(msg) (((const CO_CANrxMsg_t *)(msg))->ident)
#define CO_CANrxMsg_readDLC(msg)   (((const CO_CANrxMsg_t *)(msg))->dlc)
#define CO_CANrxMsg_readData(msg)  (((const CO_CANrxMsg_t *)(msg))->data)

/* 接收对象 */
typedef struct
{
    uint16_t ident;       /* bit 11 = RTR */
    uint16_t mask;
    void *object;
    void (*CANrx_callback)(void *object, void *message);
} CO_CANrx_t;

/* 发送对象 */
typedef struct
{
    uint32_t ident;       /* 11-bit ID, bit 15 = RTR */
    uint8_t DLC;
    uint8_t data[8];
    volatile bool_t bufferFull;
    volatile bool_t syncFlag;
} CO_CANtx_t;

/* CAN 模块对象 */
typedef struct
{
    void *CANptr;
    CO_CANrx_t *rxArray;
    uint16_t rxSize;
    CO_CANtx_t *txArray;
    uint16_t txSize;
    uint16_t CANerrorStatus;
    volatile bool_t CANnormal;
    volatile bool_t useCANrxFilters;
    volatile bool_t bufferInhibitFlag;
    volatile bool_t firstCANtxMessage;
    volatile uint16_t CANtxCount;
    uint32_t errOld;
} CO_CANmodule_t;

/* 存储条目占位 */
typedef struct
{
    void *addr;
    size_t len;
    uint8_t subIndexOD;
    uint8_t attr;
    void *addrNV;
} CO_storage_entry_t;

/* 单任务访问协议栈，不需要额外互斥锁 */
#define CO_LOCK_CAN_SEND(CAN_MODULE)
#define CO_UNLOCK_CAN_SEND(CAN_MODULE)
#define CO_LOCK_EMCY(CAN_MODULE)
#define CO_UNLOCK_EMCY(CAN_MODULE)
#define CO_LOCK_OD(CAN_MODULE)
#define CO_UNLOCK_OD(CAN_MODULE)

#define CO_MemoryBarrier()
#define CO_FLAG_READ(rxNew) ((rxNew) != NULL)
#define CO_FLAG_SET(rxNew)                                                                                             \
    {                                                                                                                  \
        CO_MemoryBarrier();                                                                                            \
        rxNew = (void *)1L;                                                                                            \
    }
#define CO_FLAG_CLEAR(rxNew)                                                                                           \
    {                                                                                                                  \
        CO_MemoryBarrier();                                                                                            \
        rxNew = NULL;                                                                                                  \
    }

/* 驱动桥接函数（CO_driver.c） */
void co_driver_receive(CO_CANmodule_t *CANmodule, uint16_t ident, bool_t rtr, uint8_t dlc, const uint8_t *data);
void co_driver_flush(CO_CANmodule_t *CANmodule);
uint64_t co_driver_last_tx_us(void);

#ifdef __cplusplus
}
#endif

#endif /* CO_DRIVER_TARGET_H */
