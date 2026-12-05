/*
 * CANopen node on CANopenNode v4 (third_party/canopennode), object dictionary in canopen/OD.c.
 * Everything runs in the node task: frames in via node_proto_rx, timers and PDOs in node_proto_poll.
 */
#include "node.h"

#if NODE_PROTOCOL == NODE_PROTO_CANOPEN

#include "CANopen.h"
#include "OD.h"
#include "can_core.h"

#define FIRST_HB_TIME_MS     500U
#define SDO_SRV_TIMEOUT_MS   1000U

static CO_t *co;
static bool co_ready;
static uint64_t co_last_us;
static uint8_t co_led_last = 0xFFU;

/* (Re)initialize communication. An NMT "reset node" only restarts the CANopen part: the board
 * is also the host's USB adapter, which must keep running. */
static void co_start(void)
{
  uint32_t err_info = 0U;
  uint32_t heap_used = 0U;

  co_ready = false;
  if (co == NULL)
  {
    co = CO_new(NULL, &heap_used);   /* static objects (CO_USE_GLOBALS) */
    if (co == NULL)
    {
      return;
    }
  }
  co->CANmodule->CANnormal = false;
  CO_CANsetConfigurationMode(NULL);
  CO_CANmodule_disable(co->CANmodule);
  if (CO_CANinit(co, NULL, 0U) != CO_ERROR_NO)
  {
    return;
  }
  if (CO_CANopenInit(co, NULL, NULL, OD, NULL, CO_NMT_STARTUP_TO_OPERATIONAL, FIRST_HB_TIME_MS, SDO_SRV_TIMEOUT_MS,
                     0U, false, (uint8_t)NODE_ID, &err_info) != CO_ERROR_NO)
  {
    return;
  }
  if (CO_CANopenInitPDO(co, co->em, OD, (uint8_t)NODE_ID, &err_info) != CO_ERROR_NO)
  {
    return;
  }
  CO_CANsetNormalMode(co->CANmodule);
  co_ready = true;
}

void node_proto_init(void)
{
  const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;   /* 32-bit reads only */

  OD_PERSIST_COMM.x1018_identity.serialNumber = uid[0] ^ uid[1] ^ uid[2];
  co_start();
  co_last_us = can_core_now_us64();
}

void node_proto_rx(const void *frame)
{
  const can_core_frame_t *f = (const can_core_frame_t *)frame;

  /* CANopen (CiA 301) uses 11-bit identifiers and Classic CAN frames */
  if (!co_ready || ((f->hdr.flags & (U2C_FRAME_EXT | U2C_FRAME_FD)) != 0U))
  {
    return;
  }
  co_driver_receive(co->CANmodule, (uint16_t)f->hdr.id, (f->hdr.flags & U2C_FRAME_RTR) != 0U, f->hdr.dlc, f->data);
}

void node_proto_poll(uint64_t now)
{
  const uint32_t dt = (uint32_t)(now - co_last_us);
  CO_NMT_reset_cmd_t reset;

  co_last_us = now;
  if (!co_ready)
  {
    co_start();
    return;
  }

  /* Process values into the OD (TPDO1 maps 0x2000 and 0x2001.1/.2); sine scaled to +-16000 */
  OD_RAM.x2000_counter = node_counter();
  for (int i = 0; i < OD_CNT_ARR_2001; i++)
  {
    OD_RAM.x2001_analog[i] = (int16_t)(node_value(i) * 16000.0f);
  }

  reset = CO_process(co, false, dt, NULL);
  CO_process_RPDO(co, false, dt, NULL);
  CO_process_TPDO(co, false, dt, NULL);
  co_driver_flush(co->CANmodule);

  /* RPDO1 (or an SDO write) sets 0x2002 */
  if (OD_RAM.x2002_LED != co_led_last)
  {
    co_led_last = OD_RAM.x2002_LED;
    node_led((co_led_last != 0U) ? 1U : 0U);
  }

  if (reset != CO_RESET_NOT)
  {
    co_start();
  }
}

#endif
