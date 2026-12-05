/*
 * CANopenNode target definitions for the usb2can board: the stack runs entirely in the node task
 * (myapp/node/node_canopen.c) on top of can_core's node interface, so no locking is needed.
 * Based on third_party/canopennode/example/CO_driver_target.h.
 */
#ifndef CO_DRIVER_TARGET_H
#define CO_DRIVER_TARGET_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Stack configuration (defaults in 301/CO_config.h): only what the node uses ---- */
#define CO_USE_GLOBALS                          /* static objects, no malloc */
#define CO_CONFIG_NMT           (CO_CONFIG_NMT_CALLBACK_CHANGE)
#define CO_CONFIG_HB_CONS       (0)
#define CO_CONFIG_NODE_GUARDING (0)
#define CO_CONFIG_EM            (CO_CONFIG_EM_PRODUCER)
#define CO_CONFIG_SDO_SRV       (CO_CONFIG_SDO_SRV_SEGMENTED)
#define CO_CONFIG_SDO_SRV_BUFFER_SIZE 32
#define CO_CONFIG_SDO_CLI       (0)
#define CO_CONFIG_TIME          (0)
#define CO_CONFIG_SYNC          (0)
#define CO_CONFIG_PDO           (CO_CONFIG_RPDO_ENABLE | CO_CONFIG_TPDO_ENABLE | CO_CONFIG_TPDO_TIMERS_ENABLE)
#define CO_CONFIG_STORAGE       (0)
#define CO_CONFIG_LEDS          (0)
#define CO_CONFIG_GFC           (0)
#define CO_CONFIG_SRDO          (0)
#define CO_CONFIG_LSS           (0)
#define CO_CONFIG_GTW           (0)
#define CO_CONFIG_TRACE         (0)
#define CO_CONFIG_FIFO          (0)

/* Basic definitions (Cortex-M is little endian) */
#define CO_LITTLE_ENDIAN
#define CO_SWAP_16(x) x
#define CO_SWAP_32(x) x
#define CO_SWAP_64(x) x
typedef uint_fast8_t bool_t;
typedef float float32_t;
typedef double float64_t;

/* Received frame as handed to the CANrx callbacks */
typedef struct
{
  uint16_t ident;       /* 11-bit identifier */
  uint8_t dlc;
  uint8_t data[8];
} CO_CANrxMsg_t;

#define CO_CANrxMsg_readIdent(msg) (((const CO_CANrxMsg_t *)(msg))->ident)
#define CO_CANrxMsg_readDLC(msg)   (((const CO_CANrxMsg_t *)(msg))->dlc)
#define CO_CANrxMsg_readData(msg)  (((const CO_CANrxMsg_t *)(msg))->data)

/* Received frame object */
typedef struct
{
  uint16_t ident;       /* bit 11 = RTR */
  uint16_t mask;
  void *object;
  void (*CANrx_callback)(void *object, void *message);
} CO_CANrx_t;

/* Transmit frame object */
typedef struct
{
  uint32_t ident;
  uint8_t DLC;
  uint8_t data[8];
  volatile bool_t bufferFull;
  volatile bool_t syncFlag;
} CO_CANtx_t;

/* CAN module object */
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

/* Data storage object for one entry (storage is disabled) */
typedef struct
{
  void *addr;
  size_t len;
  uint8_t subIndexOD;
  uint8_t attr;
  void *addrNV;
} CO_storage_entry_t;

/* Single task: nothing to lock */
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

/* Board glue (CO_driver.c) */
void co_driver_receive(CO_CANmodule_t *CANmodule, uint16_t ident, bool_t rtr, uint8_t dlc, const uint8_t *data);
void co_driver_flush(CO_CANmodule_t *CANmodule);

#ifdef __cplusplus
}
#endif

#endif /* CO_DRIVER_TARGET_H */
