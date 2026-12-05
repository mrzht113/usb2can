/*
 * CANopenNode driver for the usb2can board, on top of can_core's node interface.
 * Based on third_party/canopennode/example/CO_driver_blank.c.
 *
 *   transmit: CO_CANsend -> can_core_node_send; if the node queue is full the buffer stays
 *             "full" and co_driver_flush() (called every loop) retries it
 *   receive : node task -> co_driver_receive -> matching CANrx callback
 */
#include "301/CO_driver.h"

#include <string.h>
#include "can_core.h"

void CO_CANsetConfigurationMode(void *CANptr)
{
  (void)CANptr;
}

void CO_CANsetNormalMode(CO_CANmodule_t *CANmodule)
{
  CANmodule->CANnormal = true;
}

CO_ReturnError_t CO_CANmodule_init(CO_CANmodule_t *CANmodule, void *CANptr, CO_CANrx_t rxArray[], uint16_t rxSize,
                                   CO_CANtx_t txArray[], uint16_t txSize, uint16_t CANbitRate)
{
  (void)CANbitRate;   /* the bit rate belongs to can_core (node settings or the host's) */
  if ((CANmodule == NULL) || (rxArray == NULL) || (txArray == NULL))
  {
    return CO_ERROR_ILLEGAL_ARGUMENT;
  }
  CANmodule->CANptr = CANptr;
  CANmodule->rxArray = rxArray;
  CANmodule->rxSize = rxSize;
  CANmodule->txArray = txArray;
  CANmodule->txSize = txSize;
  CANmodule->CANerrorStatus = 0U;
  CANmodule->CANnormal = false;
  CANmodule->useCANrxFilters = false;   /* can_core delivers everything, matching is done in software */
  CANmodule->bufferInhibitFlag = false;
  CANmodule->firstCANtxMessage = true;
  CANmodule->CANtxCount = 0U;
  CANmodule->errOld = 0U;
  for (uint16_t i = 0U; i < rxSize; i++)
  {
    rxArray[i].ident = 0U;
    rxArray[i].mask = 0xFFFFU;
    rxArray[i].object = NULL;
    rxArray[i].CANrx_callback = NULL;
  }
  for (uint16_t i = 0U; i < txSize; i++)
  {
    txArray[i].bufferFull = false;
  }
  return CO_ERROR_NO;
}

void CO_CANmodule_disable(CO_CANmodule_t *CANmodule)
{
  if (CANmodule != NULL)
  {
    CANmodule->CANnormal = false;
  }
}

CO_ReturnError_t CO_CANrxBufferInit(CO_CANmodule_t *CANmodule, uint16_t index, uint16_t ident, uint16_t mask,
                                    bool_t rtr, void *object, void (*CANrx_callback)(void *object, void *message))
{
  CO_CANrx_t *buffer;

  if ((CANmodule == NULL) || (object == NULL) || (CANrx_callback == NULL) || (index >= CANmodule->rxSize))
  {
    return CO_ERROR_ILLEGAL_ARGUMENT;
  }
  buffer = &CANmodule->rxArray[index];
  buffer->object = object;
  buffer->CANrx_callback = CANrx_callback;
  buffer->ident = (uint16_t)((ident & 0x07FFU) | (rtr ? 0x0800U : 0U));
  buffer->mask = (uint16_t)((mask & 0x07FFU) | 0x0800U);
  return CO_ERROR_NO;
}

CO_CANtx_t *CO_CANtxBufferInit(CO_CANmodule_t *CANmodule, uint16_t index, uint16_t ident, bool_t rtr,
                               uint8_t noOfBytes, bool_t syncFlag)
{
  CO_CANtx_t *buffer;

  if ((CANmodule == NULL) || (index >= CANmodule->txSize))
  {
    return NULL;
  }
  buffer = &CANmodule->txArray[index];
  buffer->ident = ((uint32_t)ident & 0x07FFU) | (rtr ? 0x8000U : 0U);
  buffer->DLC = noOfBytes;
  buffer->bufferFull = false;
  buffer->syncFlag = syncFlag;
  return buffer;
}

static bool co_driver_send(const CO_CANtx_t *buffer)
{
  can_core_frame_t f;

  f.hdr.id = buffer->ident & 0x07FFU;
  f.hdr.flags = ((buffer->ident & 0x8000U) != 0U) ? U2C_FRAME_RTR : 0U;
  f.hdr.dlc = (buffer->DLC > 8U) ? 8U : buffer->DLC;
  f.hdr.channel = 0U;
  f.hdr.handle = 0U;
  f.hdr.timestamp_us = 0U;
  memcpy(f.data, buffer->data, 8U);
  return can_core_node_send(&f);
}

CO_ReturnError_t CO_CANsend(CO_CANmodule_t *CANmodule, CO_CANtx_t *buffer)
{
  CO_ReturnError_t err = CO_ERROR_NO;

  if (buffer->bufferFull)
  {
    if (!CANmodule->firstCANtxMessage)
    {
      CANmodule->CANerrorStatus |= CO_CAN_ERRTX_OVERFLOW;   /* previous frame never left */
    }
    err = CO_ERROR_TX_OVERFLOW;
  }
  if ((CANmodule->CANtxCount == 0U) && co_driver_send(buffer))
  {
    CANmodule->firstCANtxMessage = false;
    CANmodule->bufferInhibitFlag = buffer->syncFlag;
  }
  else if (!buffer->bufferFull)
  {
    /* Keep it; co_driver_flush sends it in order once the queue has room */
    buffer->bufferFull = true;
    CANmodule->CANtxCount++;
  }
  return err;
}

void co_driver_flush(CO_CANmodule_t *CANmodule)
{
  CO_CANtx_t *buffer = &CANmodule->txArray[0];

  for (uint16_t i = CANmodule->txSize; (i > 0U) && (CANmodule->CANtxCount > 0U); i--, buffer++)
  {
    if (buffer->bufferFull)
    {
      if (!co_driver_send(buffer))
      {
        break;   /* still full */
      }
      buffer->bufferFull = false;
      CANmodule->CANtxCount--;
      CANmodule->firstCANtxMessage = false;
    }
  }
}

void CO_CANclearPendingSyncPDOs(CO_CANmodule_t *CANmodule)
{
  uint32_t deleted = 0U;
  CO_CANtx_t *buffer = &CANmodule->txArray[0];

  for (uint16_t i = CANmodule->txSize; i > 0U; i--, buffer++)
  {
    if (buffer->bufferFull && buffer->syncFlag)
    {
      buffer->bufferFull = false;
      CANmodule->CANtxCount--;
      deleted++;
    }
  }
  if (deleted != 0U)
  {
    CANmodule->CANerrorStatus |= CO_CAN_ERRTX_PDO_LATE;
  }
}

/* Error state from the controller's counters */
void CO_CANmodule_process(CO_CANmodule_t *CANmodule)
{
  u2c_status_t st;
  uint32_t err;

  can_core_fill_status(&st);
  err = ((uint32_t)st.tec << 16) | ((uint32_t)st.rec << 8) | (can_core_node_rx_dropped() != 0U ? 1U : 0U);
  if (CANmodule->errOld != err)
  {
    uint16_t status = CANmodule->CANerrorStatus;

    CANmodule->errOld = err;
    if (st.state == U2C_BUS_OFF)
    {
      status |= CO_CAN_ERRTX_BUS_OFF;
    }
    else
    {
      status &= (uint16_t)(0xFFFFU ^ (CO_CAN_ERRTX_BUS_OFF | CO_CAN_ERRRX_WARNING | CO_CAN_ERRRX_PASSIVE
                                      | CO_CAN_ERRTX_WARNING | CO_CAN_ERRTX_PASSIVE));
      if (st.rec >= 128U)
      {
        status |= CO_CAN_ERRRX_WARNING | CO_CAN_ERRRX_PASSIVE;
      }
      else if (st.rec >= 96U)
      {
        status |= CO_CAN_ERRRX_WARNING;
      }
      if (st.tec >= 128U)
      {
        status |= CO_CAN_ERRTX_WARNING | CO_CAN_ERRTX_PASSIVE;
      }
      else if (st.tec >= 96U)
      {
        status |= CO_CAN_ERRTX_WARNING;
      }
      if ((status & CO_CAN_ERRTX_PASSIVE) == 0U)
      {
        status &= (uint16_t)(0xFFFFU ^ CO_CAN_ERRTX_OVERFLOW);
      }
    }
    if ((err & 1U) != 0U)
    {
      status |= CO_CAN_ERRRX_OVERFLOW;
    }
    CANmodule->CANerrorStatus = status;
  }
}

/* A frame for the node: find the CANrx object by identifier (software filter) */
void co_driver_receive(CO_CANmodule_t *CANmodule, uint16_t ident, bool_t rtr, uint8_t dlc, const uint8_t *data)
{
  CO_CANrxMsg_t msg;
  const uint16_t key = (uint16_t)((ident & 0x07FFU) | (rtr ? 0x0800U : 0U));
  CO_CANrx_t *buffer = &CANmodule->rxArray[0];

  msg.ident = ident & 0x07FFU;
  msg.dlc = (dlc > 8U) ? 8U : dlc;
  memcpy(msg.data, data, msg.dlc);
  for (uint16_t i = CANmodule->rxSize; i > 0U; i--, buffer++)
  {
    if ((buffer->CANrx_callback != NULL) && (((key ^ buffer->ident) & buffer->mask) == 0U))
    {
      buffer->CANrx_callback(buffer->object, &msg);
      break;
    }
  }
}
