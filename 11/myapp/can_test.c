#include "can_test.h"
#include "FreeRTOS.h"
#include "task.h"

/*
 * FDCAN kernel clock: HSE 24 MHz, clock divider 1.
 * Nominal 500 kbit/s (24 tq, SP 87.5 %), data 2 Mbit/s (12 tq, SP 75 %).
 * Frame: standard ID 0x123, CAN FD + BRS, 64 bytes 0x00..0x3F.
 */
#define CAN_TEST_PERIOD_MS   100U
#define CAN_TEST_ID          0x123U
#define CAN_TEST_BRS         1U      /* 0: whole frame at the nominal rate */

volatile can_test_stat_t can_test_stat;

static hal_fdcan_handle_t *can_test_fdcan;

static void can_test_update_status(void)
{
  hal_fdcan_protocol_status_t protocol;
  hal_fdcan_error_counters_t counters;

  if (HAL_FDCAN_GetProtocolStatus(can_test_fdcan, &protocol) == HAL_OK)
  {
    /* NO_CHANGE means no new error since the last read: keep the previous code */
    if (protocol.last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE)
    {
      can_test_stat.last_error = (uint32_t)protocol.last_error_code;
    }
    if (protocol.data_last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE)
    {
      can_test_stat.data_last_error = (uint32_t)protocol.data_last_error_code;
    }
    can_test_stat.bus_off = (protocol.bus_off == HAL_FDCAN_BUS_OFF_FLAG_SET) ? 1U : 0U;
  }

  if (HAL_FDCAN_GetErrorCounters(can_test_fdcan, &counters) == HAL_OK)
  {
    can_test_stat.tx_err_cnt = counters.tx_error_cnt;
    can_test_stat.rx_err_cnt = counters.rx_error_cnt;
  }

  if (can_test_stat.bus_off != 0U)
  {
    (void)HAL_FDCAN_Recover(can_test_fdcan);
    can_test_stat.recoveries++;
  }
}

static void can_test_task(void *argument)
{
  hal_fdcan_tx_header_t header;
  uint8_t data[64];

  UNUSED(argument);

  for (uint32_t i = 0U; i < sizeof(data); i++)
  {
    data[i] = (uint8_t)i;
  }

  header.d64                     = 0U;
  header.b.identifier            = CAN_TEST_ID;
  header.b.identifier_type       = HAL_FDCAN_ID_STANDARD;
  header.b.frame_type            = HAL_FDCAN_FRAME_DATA;
  header.b.data_length           = HAL_FDCAN_DATA_LEN_FDCAN_64_BYTE;
  header.b.frame_format          = HAL_FDCAN_HEADER_FRAME_FORMAT_FD_CAN;
  header.b.bit_rate_switch       = CAN_TEST_BRS ? HAL_FDCAN_BIT_RATE_SWITCH_ON : HAL_FDCAN_BIT_RATE_SWITCH_OFF;
  header.b.error_state_indicator = HAL_FDCAN_ERROR_STATE_IND_ACTIVE;
  header.b.event_fifo_control    = HAL_FDCAN_TX_EVENTS_FIFO_DISCARD;

  for (;;)
  {
    if (HAL_FDCAN_ReqTransmitMsgFromFIFOQ(can_test_fdcan, &header, data) == HAL_OK)
    {
      can_test_stat.tx_ok++;
    }
    else
    {
      can_test_stat.tx_fifo_full++;
    }

    can_test_update_status();
    vTaskDelay(pdMS_TO_TICKS(CAN_TEST_PERIOD_MS));
  }
}

void can_test_start(hal_fdcan_handle_t *hfdcan)
{
  hal_fdcan_nominal_bit_timing_t nominal = {
    .nominal_prescaler = 2U, .nominal_time_seg1 = 20U, .nominal_time_seg2 = 3U, .nominal_jump_width = 3U
  };
  hal_fdcan_data_bit_timing_t data = {
    .data_prescaler = 1U, .data_time_seg1 = 8U, .data_time_seg2 = 3U, .data_jump_width = 3U
  };
  hal_fdcan_tx_delay_comp_config_t tdc = {
    .tx_delay_comp_offset = 1U + 8U, .tx_delay_comp_win_length = 0U
  };

  if (hfdcan == NULL)
  {
    return;
  }
  can_test_fdcan = hfdcan;

  (void)HAL_FDCAN_SetClockDivider(hfdcan, HAL_FDCAN_CLOCK_DIV_1);
  (void)HAL_FDCAN_SetNominalBitTiming(hfdcan, &nominal);
  (void)HAL_FDCAN_SetDataBitTiming(hfdcan, &data);
  (void)HAL_FDCAN_SetConfigTxDelayCompensation(hfdcan, &tdc);
  (void)HAL_FDCAN_EnableTxDelayCompensation(hfdcan);
  (void)HAL_FDCAN_SetMode(hfdcan, HAL_FDCAN_MODE_NORMAL);

  if (HAL_FDCAN_Start(hfdcan) != HAL_OK)
  {
    return;
  }

  (void)xTaskCreate(can_test_task, "can_test", 256U, NULL, 9U, NULL);
}
