#ifndef _CAN_CORE_H
#define _CAN_CORE_H

#include <stdbool.h>
#include <stdint.h>
#include "stm32_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "u2c_proto.h"

/*
 * FDCAN channel engine shared by the host protocol adapters (U2C over CDC,
 * U2C v2 over vendor bulk endpoints). The adapters only translate between
 * their wire format and the calls / events below.
 *
 * The on-board protocol node (CANopen / Cyphal, myapp/node) shares the controller:
 *   - Host not connected: the node owns the bus with its own bit rate.
 *   - Host opens the channel: reopened with the host's settings, the node keeps running.
 *   - Host closes the channel: back to the node's settings.
 * The node and the host behave like two separate stations on the bus:
 *   node transmissions are reported to the host as frames with U2C_FRAME_SELF,
 *   host transmissions are delivered to the node as received frames.
 */

#define CAN_CORE_CHANNELS     1U
#define CAN_CORE_TXQ_LEN      16U

#define CAN_CORE_EV_RX        0U
#define CAN_CORE_EV_TX        1U
#define CAN_CORE_EV_BUS_ERROR 2U   /* bus errors are pending: take them with can_core_take_bus_error() */

typedef struct
{
  u2c_frame_t hdr;       /* id, flags, channel, dlc, handle, timestamp_us */
  uint8_t     data[64];
} can_core_frame_t;

typedef struct
{
  uint8_t kind;          /* CAN_CORE_EV_* */
  union
  {
    can_core_frame_t frame;
    u2c_tx_event_t   tx;
  } u;
} can_core_event_t;

void     can_core_init(hal_fdcan_handle_t *hfdcan, uint32_t event_queue_len);

/* Device time */
uint32_t can_core_now_us(void);
uint64_t can_core_now_us64(void);
uint32_t can_core_clock_hz(void);

/* Channel control, return U2C_ST_* */
uint8_t  can_core_set_bittiming(const u2c_bittiming_req_t *req, u2c_bittiming_result_t *result);
void     can_core_get_bittiming(u2c_bittiming_result_t *result);
uint8_t  can_core_open(uint8_t mode, uint8_t flags);
void     can_core_close(void);
bool     can_core_is_open(void);
void     can_core_fill_status(u2c_status_t *status);

/* Queues a frame for transmission. Failures are also reported as TX events. */
void     can_core_submit(const can_core_frame_t *frame);
uint32_t can_core_tx_free(void);

/* Next RX frame or TX result; false on timeout */
bool     can_core_event_get(can_core_event_t *event, TickType_t wait);

/* Call at least every 100 ms: timestamp wrap tracking and bus-off recovery */
void     can_core_poll(void);

/* ---- Bus errors (error frames) --------------------------------------------------
 * The protocol error interrupts merge errors into one pending record. While the host has the
 * channel open, a CAN_CORE_EV_BUS_ERROR event announces it, at most every
 * CAN_CORE_BUS_ERROR_MIN_US; errors after that are picked up by the next event or by polling
 * can_core_take_bus_error() periodically. */
#define CAN_CORE_BUS_ERROR_MIN_US 10000U

typedef struct
{
  uint8_t  code;           /* U2C_ERR_* of the last merged error */
  uint8_t  flags;          /* U2C2_BUSERR_* bits (defined in u2c2_proto.h) */
  uint8_t  state;          /* U2C_BUS_* */
  uint8_t  tec;
  uint8_t  rec;
  uint16_t count;          /* merged errors */
  uint32_t timestamp_us;   /* first merged error */
  uint32_t total;          /* errors since the host opened the channel */
} can_core_bus_error_t;

/* Takes the pending merged errors; false if there are none */
bool     can_core_take_bus_error(can_core_bus_error_t *err);

/* ---- On-board protocol node ---------------------------------------------------- */
typedef struct
{
  uint32_t bitrate;        /* nominal bit rate used while the host has not opened the channel */
  uint16_t sp;             /* sample point, 1/1000 */
  uint32_t data_bitrate;   /* 0 = Classic CAN */
  uint16_t data_sp;
} can_core_node_cfg_t;

/* Enables the node; opens the bus with cfg unless the host has it open. task is notified on
 * every frame queued for the node. Returns false if the bit rate cannot be generated. */
bool     can_core_node_start(const can_core_node_cfg_t *cfg, TaskHandle_t task);
/* The controller runs in a mode that can transmit */
bool     can_core_node_can_send(void);
/* CAN FD frames may be sent (the current configuration enables FD) */
bool     can_core_node_fd(void);
/* Queues a frame from the node; false if the queue is full or the bus cannot transmit */
bool     can_core_node_send(const can_core_frame_t *frame);
/* Next frame for the node (bus traffic and host transmissions); false if none */
bool     can_core_node_recv(can_core_frame_t *frame);
/* Frames lost because the node did not keep up */
uint32_t can_core_node_rx_dropped(void);

#endif
