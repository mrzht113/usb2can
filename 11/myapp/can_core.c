#include "can_core.h"
#include <string.h>
#include "u2c2_proto.h"
#include "task.h"
#include "queue.h"

/*
 * FDCAN kernel clock: HSE 24 MHz, clock divider 1.
 *
 *   RX FIFO 0 ISR     -> event queue (frames with DWT timestamps)
 *   TX event FIFO ISR -> event queue (transmit confirmations), wakes the tx task
 *   tx task           -> moves queued frames into the 3-deep hardware Tx FIFO
 */

#define CAN_CORE_TASK_STACK   256U
#define CAN_CORE_TASK_PRIO    9U

static hal_fdcan_handle_t *core_fdcan;
static QueueHandle_t core_txq;
static QueueHandle_t core_evq;
static TaskHandle_t core_tx_task_handle;

static volatile bool core_host_open;     /* the host has opened the channel */
static volatile uint8_t core_open_flags; /* host's U2C_OPEN_* */
static volatile bool core_hw_open;       /* the controller is running (for the host or for the node) */
static uint8_t core_hw_mode = U2C_MODE_NORMAL;
static volatile uint8_t core_hw_flags;

static u2c_timing_t core_nominal = {1U, 41U, 6U, 6U}; /* 500 kbit/s, 87.5 % */
static u2c_timing_t core_data    = {1U, 8U, 3U, 3U};  /* 2 Mbit/s, 75 %    */
static bool core_data_enabled = true;

static volatile uint32_t core_rx_frames;
static volatile uint32_t core_tx_frames;
static volatile uint32_t core_rx_overruns;
static volatile uint32_t core_tx_dropped;

/* Bus errors merged since the last can_core_take_bus_error(); written by the FDCAN interrupt */
static can_core_bus_error_t core_err;
static volatile uint32_t core_err_total;
static volatile bool core_err_announced;  /* a CAN_CORE_EV_BUS_ERROR event is in the queue */
static uint32_t core_err_last_event_us;
static uint32_t core_err_prev_tec;
static uint32_t core_err_prev_rec;
static volatile uint8_t core_last_code;   /* last protocol error; the interrupt clears LEC when it reads PSR */

/******************************************************************************/
/* Microsecond timestamps from the DWT cycle counter                          */
/******************************************************************************/
static uint32_t core_cycles_per_us = 1U;
static uint32_t core_last_cycles;
static uint64_t core_total_cycles;

static void core_time_init(void)
{
  core_cycles_per_us = HAL_RCC_GetHCLKFreq() / 1000000U;
  if (core_cycles_per_us == 0U)
  {
    core_cycles_per_us = 1U;
  }
  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* Must run at least once per counter wrap (~29 s at 144 MHz): can_core_poll() does */
uint64_t can_core_now_us64(void)
{
  uint32_t primask = __get_PRIMASK();
  uint32_t cycles;
  uint64_t total;

  __disable_irq();
  cycles = DWT->CYCCNT;
  core_total_cycles += (uint32_t)(cycles - core_last_cycles);
  core_last_cycles = cycles;
  total = core_total_cycles;
  __set_PRIMASK(primask);

  return total / core_cycles_per_us;
}

uint32_t can_core_now_us(void)
{
  return (uint32_t)can_core_now_us64();
}

uint32_t can_core_clock_hz(void)
{
  return HAL_FDCAN_GetClockFreq(core_fdcan);
}

/******************************************************************************/
/* Bit timing                                                                 */
/******************************************************************************/
static bool core_calc_timing(uint32_t clock, uint32_t bitrate, uint32_t sp,
                             uint32_t presc_max, uint32_t seg1_max, uint32_t seg2_max, uint32_t sjw_max,
                             u2c_timing_t *out)
{
  if ((bitrate == 0U) || (sp == 0U) || (sp >= 1000U))
  {
    return false;
  }

  /* Smallest prescaler first: most time quanta per bit, best sample point resolution */
  for (uint32_t presc = 1U; presc <= presc_max; presc++)
  {
    uint32_t div = presc * bitrate;
    uint32_t tq;
    uint32_t sample;
    uint32_t seg1;
    uint32_t seg2;

    if ((clock % div) != 0U)
    {
      continue;
    }
    tq = clock / div;
    if ((tq < 4U) || (tq > 1U + seg1_max + seg2_max))
    {
      continue;
    }

    sample = ((tq * sp) + 500U) / 1000U; /* quanta up to and including the sample point */
    if (sample < 2U)
    {
      sample = 2U;
    }
    if (sample > tq - 1U)
    {
      sample = tq - 1U;
    }
    seg1 = sample - 1U;
    seg2 = tq - sample;
    if (seg1 > seg1_max)
    {
      seg1 = seg1_max;
      seg2 = tq - 1U - seg1;
    }
    if (seg2 > seg2_max)
    {
      seg2 = seg2_max;
      seg1 = tq - 1U - seg2;
    }
    if ((seg1 < 1U) || (seg2 < 1U) || (seg1 > seg1_max) || (seg2 > seg2_max))
    {
      continue;
    }

    out->prescaler = (uint16_t)presc;
    out->seg1 = (uint16_t)seg1;
    out->seg2 = (uint16_t)seg2;
    out->sjw = (uint16_t)((seg2 < sjw_max) ? seg2 : sjw_max);
    return true;
  }
  return false;
}

static bool core_nominal_valid(const u2c_timing_t *t)
{
  return (t->prescaler >= 1U) && (t->prescaler <= 512U) && (t->seg1 >= 1U) && (t->seg1 <= 256U)
         && (t->seg2 >= 1U) && (t->seg2 <= 128U) && (t->sjw >= 1U) && (t->sjw <= 128U);
}

static bool core_data_valid(const u2c_timing_t *t)
{
  return (t->prescaler >= 1U) && (t->prescaler <= 32U) && (t->seg1 >= 1U) && (t->seg1 <= 32U)
         && (t->seg2 >= 1U) && (t->seg2 <= 16U) && (t->sjw >= 1U) && (t->sjw <= 16U);
}

static uint32_t core_bitrate_of(uint32_t clock, const u2c_timing_t *t)
{
  return clock / ((uint32_t)t->prescaler * (1U + t->seg1 + t->seg2));
}

static uint16_t core_sp_of(const u2c_timing_t *t)
{
  return (uint16_t)(((1U + t->seg1) * 1000U) / (1U + t->seg1 + t->seg2));
}

void can_core_get_bittiming(u2c_bittiming_result_t *res)
{
  const uint32_t clock = can_core_clock_hz();

  res->nominal = core_nominal;
  res->data = core_data;
  res->nominal_bitrate = core_bitrate_of(clock, &core_nominal);
  res->data_bitrate = core_data_enabled ? core_bitrate_of(clock, &core_data) : 0U;
  res->nominal_sp = core_sp_of(&core_nominal);
  res->data_sp = core_data_enabled ? core_sp_of(&core_data) : 0U;
}

uint8_t can_core_set_bittiming(const u2c_bittiming_req_t *req, u2c_bittiming_result_t *result)
{
  const uint32_t clock = can_core_clock_hz();
  u2c_timing_t nominal;
  u2c_timing_t data;
  bool data_enabled;

  if (req->channel >= CAN_CORE_CHANNELS)
  {
    return U2C_ST_BAD_CHANNEL;
  }
  if (core_host_open)   /* the node's own settings are kept separately */
  {
    return U2C_ST_BAD_STATE;
  }

  if ((req->flags & U2C_BT_RAW) != 0U)
  {
    nominal = req->nominal_raw;
    data = req->data_raw;
    data_enabled = true;
    if (!core_nominal_valid(&nominal) || !core_data_valid(&data))
    {
      return U2C_ST_INVALID_PARAM;
    }
  }
  else
  {
    data_enabled = req->data_bitrate != 0U;
    if (!core_calc_timing(clock, req->nominal_bitrate, (req->nominal_sp != 0U) ? req->nominal_sp : 875U,
                          512U, 256U, 128U, 128U, &nominal))
    {
      return U2C_ST_INVALID_PARAM;
    }
    if (data_enabled)
    {
      if (!core_calc_timing(clock, req->data_bitrate, (req->data_sp != 0U) ? req->data_sp : 750U,
                            32U, 32U, 16U, 16U, &data))
      {
        return U2C_ST_INVALID_PARAM;
      }
    }
    else
    {
      data = core_data; /* unused, but the controller still needs a valid value */
    }
  }

  core_nominal = nominal;
  core_data = data;
  core_data_enabled = data_enabled;
  if (result != NULL)
  {
    can_core_get_bittiming(result);
  }
  return U2C_ST_OK;
}

/******************************************************************************/
/* Frames in flight and the node's queues                                     */
/******************************************************************************/
/*
 * Every frame handed to the hardware takes a slot; the slot index is the FDCAN message marker.
 * The Tx event tells who sent it (host or node) and still has the data, so that
 *   - host frames are confirmed with the host's handle and also delivered to the node,
 *   - node frames are echoed to the host with U2C_FRAME_SELF.
 * The hardware Tx FIFO is 3 deep, so 8 slots are never exhausted in practice.
 */
#define CORE_SLOTS   8U
#define NODE_RXQ_LEN 16U
#define NODE_TXQ_LEN 8U

typedef struct
{
  volatile uint8_t used;
  uint8_t node;
  uint8_t handle;           /* host handle (for host frames) */
  can_core_frame_t frame;
} core_slot_t;

static core_slot_t core_slots[CORE_SLOTS];

/* Node rings: static, so they do not take from the FreeRTOS heap.
 * rx: written only from the FDCAN interrupt (Rx FIFO and Tx event share one line), read by the node task.
 * tx: written by the node task, read by the Tx task. */
static can_core_frame_t node_rx[NODE_RXQ_LEN];
static volatile uint8_t node_rx_head;
static volatile uint8_t node_rx_tail;
static can_core_frame_t node_tx[NODE_TXQ_LEN];
static volatile uint8_t node_tx_head;
static volatile uint8_t node_tx_tail;
static volatile uint32_t node_rx_dropped;

static volatile bool core_node_on;
static TaskHandle_t core_node_task;
static u2c_timing_t core_node_nominal;
static u2c_timing_t core_node_data;
static bool core_node_data_enabled;

static int core_slot_alloc(void)
{
  int found = -1;

  taskENTER_CRITICAL();
  for (uint32_t i = 0U; i < CORE_SLOTS; i++)
  {
    if (core_slots[i].used == 0U)
    {
      core_slots[i].used = 1U;
      found = (int)i;
      break;
    }
  }
  taskEXIT_CRITICAL();
  return found;
}

static void core_slots_reset(void)
{
  for (uint32_t i = 0U; i < CORE_SLOTS; i++)
  {
    core_slots[i].used = 0U;
  }
}

static void node_rx_push_isr(const can_core_frame_t *f, BaseType_t *woken)
{
  const uint8_t next = (uint8_t)((node_rx_head + 1U) % NODE_RXQ_LEN);

  if (!core_node_on)
  {
    return;
  }
  if (next == node_rx_tail)
  {
    node_rx_dropped++;
    return;
  }
  node_rx[node_rx_head] = *f;
  node_rx_head = next;
  if (core_node_task != NULL)
  {
    vTaskNotifyGiveFromISR(core_node_task, woken);
  }
}

static bool node_tx_pop(can_core_frame_t *f)
{
  if (node_tx_tail == node_tx_head)
  {
    return false;
  }
  *f = node_tx[node_tx_tail];
  node_tx_tail = (uint8_t)((node_tx_tail + 1U) % NODE_TXQ_LEN);
  return true;
}

/******************************************************************************/
/* Interrupts                                                                 */
/******************************************************************************/
static void core_rx_fifo0_cb(hal_fdcan_handle_t *hfdcan, uint32_t interrupts_list)
{
  BaseType_t woken = pdFALSE;
  hal_fdcan_rx_header_t header;
  can_core_event_t ev;
  uint32_t level;

  if ((interrupts_list & HAL_FDCAN_IT_RX_FIFO_0_MSG_LOST) != 0U)
  {
    core_rx_overruns++;
  }

  /* Drain the whole FIFO here: it is only 3 elements deep */
  HAL_FDCAN_GetRxFifoFillLevel(hfdcan, HAL_FDCAN_RX_FIFO_0, &level);
  while (level-- > 0U)
  {
    if (HAL_FDCAN_GetReceivedMessage(hfdcan, HAL_FDCAN_RX_FIFO_0, &header, ev.u.frame.data) != HAL_OK)
    {
      break;
    }

    ev.kind = CAN_CORE_EV_RX;
    ev.u.frame.hdr.id = header.b.identifier;
    ev.u.frame.hdr.channel = 0U;
    ev.u.frame.hdr.dlc = (uint8_t)header.b.data_length;
    ev.u.frame.hdr.handle = 0U;
    ev.u.frame.hdr.timestamp_us = can_core_now_us();
    ev.u.frame.hdr.flags = 0U;
    if (header.b.identifier_type == HAL_FDCAN_ID_EXTENDED)
    {
      ev.u.frame.hdr.flags |= U2C_FRAME_EXT;
    }
    if (header.b.frame_format == HAL_FDCAN_HEADER_FRAME_FORMAT_FD_CAN)
    {
      ev.u.frame.hdr.flags |= U2C_FRAME_FD;
      if (header.b.bit_rate_switch == HAL_FDCAN_BIT_RATE_SWITCH_ON)
      {
        ev.u.frame.hdr.flags |= U2C_FRAME_BRS;
      }
      if (header.b.error_state_indicator == HAL_FDCAN_ERROR_STATE_IND_PASSIVE)
      {
        ev.u.frame.hdr.flags |= U2C_FRAME_ESI;
      }
    }
    else if (header.b.frame_type == HAL_FDCAN_FRAME_REMOTE)
    {
      ev.u.frame.hdr.flags |= U2C_FRAME_RTR;
    }

    core_rx_frames++;
    if (core_host_open && (xQueueSendFromISR(core_evq, &ev, &woken) != pdTRUE))
    {
      core_rx_overruns++;
    }
    node_rx_push_isr(&ev.u.frame, &woken);
  }

  portYIELD_FROM_ISR(woken);
}

static void core_tx_event_cb(hal_fdcan_handle_t *hfdcan, uint32_t interrupts_list)
{
  BaseType_t woken = pdFALSE;
  hal_fdcan_tx_evt_fifo_header_t tx_event;
  can_core_event_t ev;
  uint32_t level;

  UNUSED(interrupts_list);

  HAL_FDCAN_GetTxEventFifoFillLevel(hfdcan, &level);
  while (level-- > 0U)
  {
    core_slot_t *slot;

    if (HAL_FDCAN_GetTxEvent(hfdcan, &tx_event) != HAL_OK)
    {
      break;
    }
    core_tx_frames++;
    if (tx_event.b.message_marker >= CORE_SLOTS)
    {
      continue;
    }
    slot = &core_slots[tx_event.b.message_marker];
    if (slot->used == 0U)
    {
      continue; /* the channel was restarted meanwhile */
    }
    slot->frame.hdr.timestamp_us = can_core_now_us();

    if (slot->node != 0U)
    {
      /* Node frame: the host sees it as an outgoing frame of this station */
      if (core_host_open)
      {
        ev.kind = CAN_CORE_EV_RX;
        ev.u.frame = slot->frame;
        ev.u.frame.hdr.flags |= U2C_FRAME_SELF;
        ev.u.frame.hdr.handle = 0U;
        (void)xQueueSendFromISR(core_evq, &ev, &woken);
      }
    }
    else
    {
      if (core_host_open && ((core_open_flags & U2C_OPEN_TX_EVENTS) != 0U))
      {
        ev.kind = CAN_CORE_EV_TX;
        ev.u.tx.channel = 0U;
        ev.u.tx.handle = slot->handle;
        ev.u.tx.status = U2C_TX_SENT;
        ev.u.tx.reserved = 0U;
        ev.u.tx.timestamp_us = slot->frame.hdr.timestamp_us;
        (void)xQueueSendFromISR(core_evq, &ev, &woken);
      }
      /* The node is another station on the bus: it receives what the host sends */
      node_rx_push_isr(&slot->frame, &woken);
    }
    slot->used = 0U;
  }

  /* A Tx FIFO slot is free again */
  if (core_tx_task_handle != NULL)
  {
    vTaskNotifyGiveFromISR(core_tx_task_handle, &woken);
  }
  portYIELD_FROM_ISR(woken);
}

static uint8_t core_state_of(const hal_fdcan_protocol_status_t *protocol)
{
  if (protocol->bus_off == HAL_FDCAN_BUS_OFF_FLAG_SET)
  {
    return U2C_BUS_OFF;
  }
  if (protocol->error_status == HAL_FDCAN_ERROR_PASSIVE)
  {
    return U2C_BUS_ERROR_PASSIVE;
  }
  if (protocol->error_warning == HAL_FDCAN_WARNING_ERROR_ANY_COUNTER_OVER_LIMIT)
  {
    return U2C_BUS_ERROR_WARNING;
  }
  return U2C_BUS_ERROR_ACTIVE;
}

/* Protocol error in the arbitration / data phase (PEA / PED): one or more error frames.
 * Reading PSR also clears LEC / DLEC, reading ECR clears the error logging counter CEL. */
static void core_error_cb(hal_fdcan_handle_t *hfdcan)
{
  const uint32_t codes = HAL_FDCAN_GetLastErrorCodes(hfdcan);
  hal_fdcan_protocol_status_t protocol;
  hal_fdcan_error_counters_t counters;
  BaseType_t woken = pdFALSE;
  uint32_t code = U2C_ERR_NONE;
  uint32_t flags = 0U;
  uint32_t n;

  hfdcan->last_error_codes = HAL_FDCAN_ERROR_NONE;   /* the HAL accumulates them */
  if ((codes & (HAL_FDCAN_ERROR_PROTOCOL_ARBT | HAL_FDCAN_ERROR_PROTOCOL_DATA | HAL_FDCAN_ERROR_LOG_OVERFLOW)) == 0U)
  {
    return;
  }
  if ((HAL_FDCAN_GetProtocolStatus(hfdcan, &protocol) != HAL_OK)
      || (HAL_FDCAN_GetErrorCounters(hfdcan, &counters) != HAL_OK))
  {
    return;
  }

  /* Without CAN FD, garbage on the bus (e.g. a wrong bit rate) can still look like the data phase
     of an FD frame to the controller: only report data phase errors when FD is enabled */
  if (((codes & HAL_FDCAN_ERROR_PROTOCOL_DATA) != 0U) && ((core_hw_flags & U2C_OPEN_FD) != 0U)
      && (protocol.data_last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE)
      && (protocol.data_last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NONE))
  {
    code = (uint32_t)protocol.data_last_error_code;
    flags |= U2C2_BUSERR_DATA_PHASE;
  }
  if ((protocol.last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE)
      && (protocol.last_error_code != HAL_FDCAN_PROTOCOL_ERROR_NONE))
  {
    code = (uint32_t)protocol.last_error_code;
  }
  /* can_core_fill_status() may have read (and cleared) LEC first: use the last known code */
  if (code == U2C_ERR_NONE)
  {
    code = core_last_code;
  }
  /* Who saw it: counter that rose; ack and bit errors are only detected while transmitting */
  if ((counters.tx_error_cnt > core_err_prev_tec) || (code == U2C_ERR_ACK) || (code == U2C_ERR_BIT0)
      || (code == U2C_ERR_BIT1))
  {
    flags |= U2C2_BUSERR_TX;
  }
  if (counters.rx_error_cnt > core_err_prev_rec)
  {
    flags |= U2C2_BUSERR_RX;
  }
  if ((codes & HAL_FDCAN_ERROR_LOG_OVERFLOW) != 0U)
  {
    flags |= U2C2_BUSERR_LOST;
  }
  core_err_prev_tec = counters.tx_error_cnt;
  core_err_prev_rec = counters.rx_error_cnt;
  /* During bus-off recovery LEC reports a bit 0 error for every 11 recessive bits counted:
     that is recovery progress, not error frames on the bus */
  if ((protocol.bus_off == HAL_FDCAN_BUS_OFF_FLAG_SET) && (code == U2C_ERR_BIT0))
  {
    return;
  }
  /* CEL counts the errors since the last ECR read, so none is lost if interrupts were merged */
  n = (counters.global_cnt > 1U) ? counters.global_cnt : 1U;

  if (core_err.count == 0U)
  {
    core_err.timestamp_us = can_core_now_us();
    core_err.flags = 0U;
    core_err.code = (uint8_t)code;
  }
  else if ((code != U2C_ERR_NONE) && (code != core_err.code))
  {
    flags |= U2C2_BUSERR_MIXED;
  }
  if (code != U2C_ERR_NONE)
  {
    core_err.code = (uint8_t)code;
    core_last_code = (uint8_t)code;
  }
  core_err.flags |= (uint8_t)flags;
  core_err.state = core_state_of(&protocol);
  core_err.tec = (uint8_t)counters.tx_error_cnt;
  core_err.rec = (uint8_t)counters.rx_error_cnt;
  core_err.count = (uint16_t)(((uint32_t)core_err.count + n > 0xFFFFU) ? 0xFFFFU : core_err.count + n);
  core_err_total += n;

  if (core_host_open && !core_err_announced
      && ((uint32_t)(core_err.timestamp_us - core_err_last_event_us) >= CAN_CORE_BUS_ERROR_MIN_US))
  {
    can_core_event_t ev;

    ev.kind = CAN_CORE_EV_BUS_ERROR;
    if (xQueueSendFromISR(core_evq, &ev, &woken) == pdTRUE)
    {
      core_err_announced = true;
      core_err_last_event_us = core_err.timestamp_us;
    }
  }
  portYIELD_FROM_ISR(woken);
}

bool can_core_take_bus_error(can_core_bus_error_t *err)
{
  bool have;

  taskENTER_CRITICAL();   /* masks the FDCAN interrupt (priority 7) */
  have = core_err.count != 0U;
  if (have)
  {
    *err = core_err;
    err->total = core_err_total;
    core_err.count = 0U;
  }
  core_err_announced = false;
  taskEXIT_CRITICAL();
  return have;
}

static void core_err_reset(void)
{
  taskENTER_CRITICAL();
  memset(&core_err, 0, sizeof(core_err));
  core_err_total = 0U;
  core_err_announced = false;
  core_err_prev_tec = 0U;
  core_err_prev_rec = 0U;
  core_last_code = U2C_ERR_NONE;
  taskEXIT_CRITICAL();
}

/******************************************************************************/
/* Controller                                                                 */
/******************************************************************************/
static void core_post_tx_result(uint8_t channel, uint8_t handle, uint8_t status)
{
  can_core_event_t ev;

  if (status != U2C_TX_SENT)
  {
    core_tx_dropped++;
  }
  ev.kind = CAN_CORE_EV_TX;
  ev.u.tx.channel = channel;
  ev.u.tx.handle = handle;
  ev.u.tx.status = status;
  ev.u.tx.reserved = 0U;
  ev.u.tx.timestamp_us = can_core_now_us();
  (void)xQueueSend(core_evq, &ev, 0);
}

static uint8_t core_hw_start(const u2c_timing_t *nom, const u2c_timing_t *dat, bool data_enabled,
                             uint8_t mode, uint8_t flags)
{
  static const hal_fdcan_mode_t modes[4] =
  {
    HAL_FDCAN_MODE_NORMAL, HAL_FDCAN_MODE_BUS_MONITORING,
    HAL_FDCAN_MODE_INTERNAL_LOOPBACK, HAL_FDCAN_MODE_EXTERNAL_LOOPBACK
  };
  hal_fdcan_nominal_bit_timing_t nominal;
  hal_fdcan_data_bit_timing_t data;
  hal_fdcan_tx_delay_comp_config_t tdc;
  const uint32_t clock = can_core_clock_hz();

  nominal.nominal_prescaler  = nom->prescaler;
  nominal.nominal_time_seg1  = nom->seg1;
  nominal.nominal_time_seg2  = nom->seg2;
  nominal.nominal_jump_width = nom->sjw;
  data.data_prescaler        = dat->prescaler;
  data.data_time_seg1        = dat->seg1;
  data.data_time_seg2        = dat->seg2;
  data.data_jump_width       = dat->sjw;
  if ((HAL_FDCAN_SetNominalBitTiming(core_fdcan, &nominal) != HAL_OK)
      || (HAL_FDCAN_SetDataBitTiming(core_fdcan, &data) != HAL_OK))
  {
    return U2C_ST_HW_ERROR;
  }

  /* Transmitter delay compensation is required above 1 Mbit/s in the data phase */
  if (data_enabled && (core_bitrate_of(clock, dat) > 1000000U))
  {
    tdc.tx_delay_comp_offset     = (uint32_t)dat->prescaler * (1U + dat->seg1);
    tdc.tx_delay_comp_win_length = 0U;
    (void)HAL_FDCAN_SetConfigTxDelayCompensation(core_fdcan, &tdc);
    (void)HAL_FDCAN_EnableTxDelayCompensation(core_fdcan);
  }
  else
  {
    (void)HAL_FDCAN_DisableTxDelayCompensation(core_fdcan);
  }

  if ((flags & U2C_OPEN_NO_AUTO_RETX) != 0U)
  {
    (void)HAL_FDCAN_DisableAutoRetransmission(core_fdcan);
  }
  else
  {
    (void)HAL_FDCAN_EnableAutoRetransmission(core_fdcan);
  }

  if (HAL_FDCAN_SetMode(core_fdcan, modes[mode]) != HAL_OK)
  {
    return U2C_ST_HW_ERROR;
  }

  core_slots_reset();
  core_hw_mode = mode;
  core_hw_flags = flags;
  if (HAL_FDCAN_Start(core_fdcan) != HAL_OK)
  {
    return U2C_ST_HW_ERROR;
  }
  core_hw_open = true;
  return U2C_ST_OK;
}

static void core_hw_stop(void)
{
  if (core_hw_open)
  {
    core_hw_open = false;
    (void)HAL_FDCAN_Stop(core_fdcan);
  }
  core_slots_reset();
}

/* Host not using the bus: hand it to the node (if enabled) */
static void core_node_resume(void)
{
  if (core_node_on && !core_host_open && !core_hw_open)
  {
    (void)core_hw_start(&core_node_nominal, &core_node_data, core_node_data_enabled, U2C_MODE_NORMAL,
                        core_node_data_enabled ? U2C_OPEN_FD : 0U);
  }
}

/******************************************************************************/
/* Channel (host side)                                                        */
/******************************************************************************/
uint8_t can_core_open(uint8_t mode, uint8_t flags)
{
  uint8_t status;

  if (core_host_open)
  {
    return U2C_ST_BAD_STATE;
  }
  if (mode > U2C_MODE_LOOPBACK_EXT)
  {
    return U2C_ST_INVALID_PARAM;
  }

  core_hw_stop();   /* the node may be running with its own settings */
  (void)xQueueReset(core_txq);
  (void)xQueueReset(core_evq);
  core_rx_frames = 0U;
  core_tx_frames = 0U;
  core_rx_overruns = 0U;
  core_tx_dropped = 0U;
  core_err_reset();
  core_open_flags = flags;

  status = core_hw_start(&core_nominal, &core_data, core_data_enabled, mode, flags);
  if (status != U2C_ST_OK)
  {
    core_hw_stop();
    core_node_resume();
    return status;
  }
  core_host_open = true;
  return U2C_ST_OK;
}

void can_core_close(void)
{
  can_core_frame_t item;

  if (core_host_open)
  {
    core_host_open = false;
    core_hw_stop();
  }
  /* Everything still queued by the host is reported as aborted */
  while (xQueueReceive(core_txq, &item, 0) == pdTRUE)
  {
    core_post_tx_result(item.hdr.channel, item.hdr.handle, U2C_TX_ABORTED);
  }
  core_node_resume();
}

bool can_core_is_open(void)
{
  return core_host_open;
}

void can_core_submit(const can_core_frame_t *f)
{
  const bool ext = (f->hdr.flags & U2C_FRAME_EXT) != 0U;
  const bool fd = (f->hdr.flags & U2C_FRAME_FD) != 0U;

  if ((f->hdr.channel >= CAN_CORE_CHANNELS) || (f->hdr.dlc > 15U)
      || (f->hdr.id > (ext ? 0x1FFFFFFFU : 0x7FFU))
      || (!fd && (f->hdr.dlc > 8U))
      || (fd && ((f->hdr.flags & U2C_FRAME_RTR) != 0U))
      || (fd && ((core_open_flags & U2C_OPEN_FD) == 0U)))
  {
    core_post_tx_result(f->hdr.channel, f->hdr.handle, U2C_TX_INVALID);
  }
  else if (!core_host_open)
  {
    core_post_tx_result(f->hdr.channel, f->hdr.handle, U2C_TX_NOT_OPEN);
  }
  else if (core_hw_mode == U2C_MODE_LISTEN_ONLY)
  {
    core_post_tx_result(f->hdr.channel, f->hdr.handle, U2C_TX_LISTEN_ONLY);
  }
  else if (xQueueSend(core_txq, f, 0) != pdTRUE)
  {
    core_post_tx_result(f->hdr.channel, f->hdr.handle, U2C_TX_QUEUE_FULL);
  }
  else if (core_tx_task_handle != NULL)
  {
    xTaskNotifyGive(core_tx_task_handle);
  }
}

uint32_t can_core_tx_free(void)
{
  return (uint32_t)uxQueueSpacesAvailable(core_txq);
}

bool can_core_event_get(can_core_event_t *event, TickType_t wait)
{
  return xQueueReceive(core_evq, event, wait) == pdTRUE;
}

void can_core_fill_status(u2c_status_t *st)
{
  hal_fdcan_protocol_status_t protocol;
  hal_fdcan_error_counters_t counters;

  memset(st, 0, sizeof(*st));
  st->channel = 0U;
  st->state = U2C_BUS_STOPPED;
  if (core_hw_open && (HAL_FDCAN_GetProtocolStatus(core_fdcan, &protocol) == HAL_OK)
      && (HAL_FDCAN_GetErrorCounters(core_fdcan, &counters) == HAL_OK))
  {
    st->state = core_state_of(&protocol);
    st->tec = (uint8_t)counters.tx_error_cnt;
    st->rec = (uint8_t)counters.rx_error_cnt;
    st->last_error = ((protocol.last_error_code == HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE)
                      || (protocol.last_error_code == HAL_FDCAN_PROTOCOL_ERROR_NONE))
                     ? core_last_code : (uint8_t)protocol.last_error_code;
    st->data_last_error = (protocol.data_last_error_code == HAL_FDCAN_PROTOCOL_ERROR_NO_CHANGE) ? 0U : (uint8_t)protocol.data_last_error_code;
  }
  st->rx_frames = core_rx_frames;
  st->tx_frames = core_tx_frames;
  st->rx_overruns = core_rx_overruns;
  st->tx_dropped = core_tx_dropped;
  st->timestamp_us = can_core_now_us();
}

void can_core_poll(void)
{
  hal_fdcan_protocol_status_t protocol;

  (void)can_core_now_us64(); /* keeps the 64-bit cycle count across counter wraps */

  if (core_hw_open && (HAL_FDCAN_GetProtocolStatus(core_fdcan, &protocol) == HAL_OK)
      && (protocol.bus_off == HAL_FDCAN_BUS_OFF_FLAG_SET))
  {
    (void)HAL_FDCAN_Recover(core_fdcan);
  }
}

/******************************************************************************/
/* Node                                                                       */
/******************************************************************************/
bool can_core_node_start(const can_core_node_cfg_t *cfg, TaskHandle_t task)
{
  const uint32_t clock = can_core_clock_hz();
  u2c_timing_t nominal;
  u2c_timing_t data = core_data;

  if (!core_calc_timing(clock, cfg->bitrate, (cfg->sp != 0U) ? cfg->sp : 875U, 512U, 256U, 128U, 128U, &nominal))
  {
    return false;
  }
  if ((cfg->data_bitrate != 0U)
      && !core_calc_timing(clock, cfg->data_bitrate, (cfg->data_sp != 0U) ? cfg->data_sp : 750U,
                           32U, 32U, 16U, 16U, &data))
  {
    return false;
  }
  core_node_nominal = nominal;
  core_node_data = data;
  core_node_data_enabled = cfg->data_bitrate != 0U;
  core_node_task = task;
  core_node_on = true;
  core_node_resume();
  return true;
}

bool can_core_node_can_send(void)
{
  return core_hw_open && (core_hw_mode != U2C_MODE_LISTEN_ONLY);
}

bool can_core_node_fd(void)
{
  return core_hw_open && ((core_hw_flags & U2C_OPEN_FD) != 0U);
}

bool can_core_node_send(const can_core_frame_t *f)
{
  const bool fd = (f->hdr.flags & U2C_FRAME_FD) != 0U;
  uint8_t next;

  if (!can_core_node_can_send() || (fd && !can_core_node_fd()) || (!fd && (f->hdr.dlc > 8U)) || (f->hdr.dlc > 15U))
  {
    return false;
  }
  next = (uint8_t)((node_tx_head + 1U) % NODE_TXQ_LEN);
  if (next == node_tx_tail)
  {
    return false;
  }
  node_tx[node_tx_head] = *f;
  node_tx[node_tx_head].hdr.channel = 0U;
  node_tx_head = next;
  if (core_tx_task_handle != NULL)
  {
    xTaskNotifyGive(core_tx_task_handle);
  }
  return true;
}

bool can_core_node_recv(can_core_frame_t *f)
{
  if (node_rx_tail == node_rx_head)
  {
    return false;
  }
  *f = node_rx[node_rx_tail];
  node_rx_tail = (uint8_t)((node_rx_tail + 1U) % NODE_RXQ_LEN);
  return true;
}

uint32_t can_core_node_rx_dropped(void)
{
  return node_rx_dropped;
}

/******************************************************************************/
/* Tx task                                                                    */
/******************************************************************************/
static void core_tx_task(void *argument)
{
  hal_fdcan_tx_header_t header;
  can_core_frame_t item;

  UNUSED(argument);

  for (;;)
  {
    bool from_node;
    int slot;

    /* Node frames first: they are few (heartbeats, PDOs) and the node queue is short */
    if (node_tx_pop(&item))
    {
      from_node = true;
    }
    else if (xQueueReceive(core_txq, &item, 0) == pdTRUE)
    {
      from_node = false;
    }
    else
    {
      /* Notified by can_core_submit / can_core_node_send / the Tx event interrupt */
      (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }

    for (;;)
    {
      slot = -1;
      if (core_hw_open && (HAL_FDCAN_GetTxFifoFreeLevel(core_fdcan) != 0U))
      {
        slot = core_slot_alloc();
      }
      if ((slot >= 0) || !core_hw_open)
      {
        break;
      }
      /* Woken by the Tx event interrupt; the timeout covers bus-off and one-shot mode */
      (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
    }
    if (!core_hw_open)
    {
      if (!from_node)
      {
        core_post_tx_result(item.hdr.channel, item.hdr.handle, U2C_TX_ABORTED);
      }
      continue;
    }

    core_slots[slot].node = from_node ? 1U : 0U;
    core_slots[slot].handle = item.hdr.handle;
    core_slots[slot].frame = item;

    header.d64                     = 0U;
    header.b.identifier            = item.hdr.id;
    header.b.identifier_type       = ((item.hdr.flags & U2C_FRAME_EXT) != 0U) ? HAL_FDCAN_ID_EXTENDED : HAL_FDCAN_ID_STANDARD;
    header.b.frame_type            = ((item.hdr.flags & U2C_FRAME_RTR) != 0U) ? HAL_FDCAN_FRAME_REMOTE : HAL_FDCAN_FRAME_DATA;
    header.b.data_length           = (hal_fdcan_data_length_code_t)item.hdr.dlc;
    header.b.frame_format          = ((item.hdr.flags & U2C_FRAME_FD) != 0U) ? HAL_FDCAN_HEADER_FRAME_FORMAT_FD_CAN : HAL_FDCAN_HEADER_FRAME_FORMAT_CAN;
    header.b.bit_rate_switch       = ((item.hdr.flags & U2C_FRAME_BRS) != 0U) ? HAL_FDCAN_BIT_RATE_SWITCH_ON : HAL_FDCAN_BIT_RATE_SWITCH_OFF;
    header.b.error_state_indicator = HAL_FDCAN_ERROR_STATE_IND_ACTIVE;
    header.b.event_fifo_control    = HAL_FDCAN_TX_EVENTS_FIFO_STORE; /* also wakes this task */
    header.b.message_marker        = (uint32_t)slot;

    if (HAL_FDCAN_ReqTransmitMsgFromFIFOQ(core_fdcan, &header, item.data) != HAL_OK)
    {
      core_slots[slot].used = 0U;
      if (!from_node)
      {
        core_post_tx_result(item.hdr.channel, item.hdr.handle, U2C_TX_QUEUE_FULL);
      }
    }
  }
}

void can_core_init(hal_fdcan_handle_t *hfdcan, uint32_t event_queue_len)
{
  core_fdcan = hfdcan;
  core_time_init();

  core_txq = xQueueCreate(CAN_CORE_TXQ_LEN, sizeof(can_core_frame_t));
  core_evq = xQueueCreate(event_queue_len, sizeof(can_core_event_t));
  if ((hfdcan == NULL) || (core_txq == NULL) || (core_evq == NULL))
  {
    return;
  }

  /* 24 MHz HSE straight into the bit timing logic */
  (void)HAL_FDCAN_SetClockDivider(hfdcan, HAL_FDCAN_CLOCK_DIV_1);

  (void)HAL_FDCAN_RegisterRxFifo0Callback(hfdcan, core_rx_fifo0_cb);
  (void)HAL_FDCAN_RegisterTxEventFifoCallback(hfdcan, core_tx_event_cb);
  (void)HAL_FDCAN_RegisterErrorCallback(hfdcan, core_error_cb);
  (void)HAL_FDCAN_EnableInterrupts(hfdcan, HAL_FDCAN_IT_RX_FIFO_0_NEW_MSG | HAL_FDCAN_IT_RX_FIFO_0_MSG_LOST
                                   | HAL_FDCAN_IT_TX_EVT_FIFO_NEW_DATA
                                   | HAL_FDCAN_IT_ARB_PROTOCOL_ERROR | HAL_FDCAN_IT_DATA_PROTOCOL_ERROR
                                   | HAL_FDCAN_IT_ERROR_LOGGING_OVERFLOW);
  (void)HAL_FDCAN_EnableInterruptLines(hfdcan, HAL_FDCAN_IT_LINE_0);

  /* The ISR uses FreeRTOS FromISR APIs: priority must be >= configMAX_SYSCALL_INTERRUPT_PRIORITY (5) */
  HAL_CORTEX_NVIC_SetPriority(FDCAN1_IT0_IRQn, HAL_CORTEX_NVIC_PREEMP_PRIORITY_7, HAL_CORTEX_NVIC_SUB_PRIORITY_0);

  (void)xTaskCreate(core_tx_task, "can_tx", CAN_CORE_TASK_STACK, NULL, CAN_CORE_TASK_PRIO, &core_tx_task_handle);
}
