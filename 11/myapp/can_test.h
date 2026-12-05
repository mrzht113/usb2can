#ifndef _CAN_TEST_H
#define _CAN_TEST_H

#include "stm32_hal.h"

/* CAN FD physical layer bring-up: periodically sends one 64-byte frame */
typedef struct
{
  uint32_t tx_ok;          /* frames accepted by the Tx FIFO */
  uint32_t tx_fifo_full;   /* Tx FIFO full: frames not ACKed, controller keeps retrying */
  uint32_t tx_err_cnt;     /* TEC, 0 when the bus works */
  uint32_t rx_err_cnt;     /* REC */
  uint32_t last_error;     /* hal_fdcan_protocol_error_code_t, arbitration phase */
  uint32_t data_last_error;/* hal_fdcan_protocol_error_code_t, data phase (BRS) */
  uint32_t bus_off;        /* 1 while in bus-off */
  uint32_t recoveries;     /* number of bus-off recoveries */
} can_test_stat_t;

extern volatile can_test_stat_t can_test_stat;

void can_test_start(hal_fdcan_handle_t *hfdcan);

#endif
