#include "slcan.h"
#include "usb_link.h"
#include <stdbool.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

/*
 * FDCAN kernel clock: HSE 24 MHz, clock divider 1.
 * Supported commands:
 *   Sn  nominal bitrate  0:10k 1:20k 2:50k 3:100k 4:125k 5:250k 6:500k 7:750k 8:1M 9:83.3k
 *   Yn  data bitrate     1:1M 2:2M 4:4M (5M/8M cannot be derived from 24 MHz)
 *   O / L / C            open normal / open listen-only / close
 *   Mn  mode             0 normal, 1 silent, 2 external loopback, 3 internal loopback
 *   An  auto retransmit  0 off, 1 on
 *   Zn  timestamps       0 off, 1 on (ms, 0..59999)
 *   V v N F              version / firmware / serial / status
 *   t T r R d D b B      transmit classic / remote / FD / FD+BRS frame
 */

#define SLCAN_RX_QUEUE_LEN     32U
#define SLCAN_LINE_MAX         160U
#define SLCAN_USB_TX_BUF_SIZE  512U
#define SLCAN_TASK_STACK       384U
#define SLCAN_TASK_PRIO        9U

#define SLCAN_FLAG_EXT         0x01U
#define SLCAN_FLAG_RTR         0x02U
#define SLCAN_FLAG_FD          0x04U
#define SLCAN_FLAG_BRS         0x08U

typedef struct
{
  uint32_t id;
  uint16_t timestamp;
  uint8_t  flags;
  uint8_t  dlc;
  uint8_t  data[64];
} slcan_frame_t;

typedef struct
{
  uint16_t prescaler;
  uint8_t  seg1;
  uint8_t  seg2;
} slcan_timing_t;

/* 24 MHz kernel clock, sample point 87.5 % */
static const slcan_timing_t nominal_timing[10] =
{
  {100, 20, 3}, /* S0   10 kbit/s */
  { 50, 20, 3}, /* S1   20 kbit/s */
  { 20, 20, 3}, /* S2   50 kbit/s */
  { 10, 20, 3}, /* S3  100 kbit/s */
  {  8, 20, 3}, /* S4  125 kbit/s */
  {  4, 20, 3}, /* S5  250 kbit/s */
  {  2, 20, 3}, /* S6  500 kbit/s */
  {  1, 27, 4}, /* S7  750 kbit/s */
  {  1, 20, 3}, /* S8    1 Mbit/s */
  { 12, 20, 3}, /* S9 83.3 kbit/s */
};

/* 24 MHz kernel clock, indexed by the Yn digit, prescaler 0 means unsupported */
static const slcan_timing_t data_timing[10] =
{
  [1] = {1, 17, 6}, /* 1 Mbit/s, 75 % */
  [2] = {1,  8, 3}, /* 2 Mbit/s, 75 % */
  [4] = {1,  4, 1}, /* 4 Mbit/s, 83 % */
};

static const uint8_t dlc_to_len[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};
static const char hex_chars[] = "0123456789ABCDEF";

static hal_fdcan_handle_t *slcan_fdcan;
static QueueHandle_t slcan_rx_queue;

static volatile bool slcan_is_open;
static uint8_t slcan_nominal_idx = 6U;
static uint8_t slcan_data_idx = 2U;
static hal_fdcan_mode_t slcan_mode = HAL_FDCAN_MODE_NORMAL;
static bool slcan_auto_retransmit = true;
static bool slcan_timestamps;

/******************************************************************************/
/* USB side                                                                   */
/******************************************************************************/
static void slcan_usb_write(const char *buf, uint32_t len)
{
  usb_link_write(buf, len);
}

/******************************************************************************/
/* CAN side                                                                   */
/******************************************************************************/
static void slcan_fdcan_rx_fifo0_cb(hal_fdcan_handle_t *hfdcan, uint32_t interrupts_list)
{
  BaseType_t woken = pdFALSE;
  hal_fdcan_rx_header_t header;
  slcan_frame_t frame;
  uint32_t level;

  UNUSED(interrupts_list);

  /* Drain the whole FIFO here: it is only 3 elements deep */
  HAL_FDCAN_GetRxFifoFillLevel(hfdcan, HAL_FDCAN_RX_FIFO_0, &level);
  while (level-- > 0U)
  {
    if (HAL_FDCAN_GetReceivedMessage(hfdcan, HAL_FDCAN_RX_FIFO_0, &header, frame.data) != HAL_OK)
    {
      break;
    }

    frame.id        = header.b.identifier;
    frame.dlc       = (uint8_t)header.b.data_length;
    frame.timestamp = (uint16_t)(HAL_GetTick() % 60000U);
    frame.flags     = 0U;
    if (header.b.identifier_type == HAL_FDCAN_ID_EXTENDED)
    {
      frame.flags |= SLCAN_FLAG_EXT;
    }
    if (header.b.frame_format == HAL_FDCAN_HEADER_FRAME_FORMAT_FD_CAN)
    {
      frame.flags |= SLCAN_FLAG_FD;
      if (header.b.bit_rate_switch == HAL_FDCAN_BIT_RATE_SWITCH_ON)
      {
        frame.flags |= SLCAN_FLAG_BRS;
      }
    }
    else if (header.b.frame_type == HAL_FDCAN_FRAME_REMOTE)
    {
      frame.flags |= SLCAN_FLAG_RTR;
    }

    /* Frame is dropped when the queue is full */
    (void)xQueueSendFromISR(slcan_rx_queue, &frame, &woken);
  }

  portYIELD_FROM_ISR(woken);
}

static bool slcan_can_open(hal_fdcan_mode_t mode)
{
  const slcan_timing_t *nt = &nominal_timing[slcan_nominal_idx];
  const slcan_timing_t *dt = &data_timing[slcan_data_idx];
  hal_fdcan_nominal_bit_timing_t nominal;
  hal_fdcan_data_bit_timing_t data;
  hal_fdcan_tx_delay_comp_config_t tdc;

  if (slcan_is_open)
  {
    return false;
  }

  nominal.nominal_prescaler  = nt->prescaler;
  nominal.nominal_time_seg1  = nt->seg1;
  nominal.nominal_time_seg2  = nt->seg2;
  nominal.nominal_jump_width = nt->seg2;
  data.data_prescaler        = dt->prescaler;
  data.data_time_seg1        = dt->seg1;
  data.data_time_seg2        = dt->seg2;
  data.data_jump_width       = dt->seg2;

  if ((HAL_FDCAN_SetNominalBitTiming(slcan_fdcan, &nominal) != HAL_OK)
      || (HAL_FDCAN_SetDataBitTiming(slcan_fdcan, &data) != HAL_OK))
  {
    return false;
  }

  /* Transmitter delay compensation is required above 1 Mbit/s */
  if (slcan_data_idx > 1U)
  {
    tdc.tx_delay_comp_offset     = (uint32_t)dt->prescaler * (1U + dt->seg1);
    tdc.tx_delay_comp_win_length = 0U;
    (void)HAL_FDCAN_SetConfigTxDelayCompensation(slcan_fdcan, &tdc);
    (void)HAL_FDCAN_EnableTxDelayCompensation(slcan_fdcan);
  }
  else
  {
    (void)HAL_FDCAN_DisableTxDelayCompensation(slcan_fdcan);
  }

  if (slcan_auto_retransmit)
  {
    (void)HAL_FDCAN_EnableAutoRetransmission(slcan_fdcan);
  }
  else
  {
    (void)HAL_FDCAN_DisableAutoRetransmission(slcan_fdcan);
  }

  if (HAL_FDCAN_SetMode(slcan_fdcan, mode) != HAL_OK)
  {
    return false;
  }

  (void)xQueueReset(slcan_rx_queue);

  if (HAL_FDCAN_Start(slcan_fdcan) != HAL_OK)
  {
    return false;
  }

  slcan_is_open = true;
  return true;
}

static void slcan_can_close(void)
{
  if (slcan_is_open)
  {
    (void)HAL_FDCAN_Stop(slcan_fdcan);
    slcan_is_open = false;
  }
  (void)xQueueReset(slcan_rx_queue);
}

/******************************************************************************/
/* Protocol                                                                   */
/******************************************************************************/
static int slcan_hex_nibble(char c)
{
  if ((c >= '0') && (c <= '9'))
  {
    return c - '0';
  }
  if ((c >= 'A') && (c <= 'F'))
  {
    return c - 'A' + 10;
  }
  if ((c >= 'a') && (c <= 'f'))
  {
    return c - 'a' + 10;
  }
  return -1;
}

static bool slcan_parse_hex(const char *s, uint32_t digits, uint32_t *value)
{
  uint32_t v = 0U;

  for (uint32_t i = 0U; i < digits; i++)
  {
    int n = slcan_hex_nibble(s[i]);
    if (n < 0)
    {
      return false;
    }
    v = (v << 4) | (uint32_t)n;
  }
  *value = v;
  return true;
}

static bool slcan_transmit(const char *line, uint32_t len)
{
  hal_fdcan_tx_header_t header;
  uint8_t data[64];
  char cmd = line[0];
  bool ext = (cmd == 'T') || (cmd == 'R') || (cmd == 'D') || (cmd == 'B');
  bool rtr = (cmd == 'r') || (cmd == 'R');
  bool fd  = (cmd == 'd') || (cmd == 'D') || (cmd == 'b') || (cmd == 'B');
  bool brs = (cmd == 'b') || (cmd == 'B');
  uint32_t id_digits = ext ? 8U : 3U;
  uint32_t id;
  uint32_t dlc;
  uint32_t nbytes;
  uint32_t pos = 1U;

  if (!slcan_is_open || (slcan_mode == HAL_FDCAN_MODE_BUS_MONITORING) || (len < 1U + id_digits + 1U))
  {
    return false;
  }

  if (!slcan_parse_hex(&line[pos], id_digits, &id) || (id > (ext ? 0x1FFFFFFFU : 0x7FFU)))
  {
    return false;
  }
  pos += id_digits;

  if (!slcan_parse_hex(&line[pos], 1U, &dlc) || (!fd && (dlc > 8U)))
  {
    return false;
  }
  pos++;

  nbytes = rtr ? 0U : dlc_to_len[dlc];
  if (len < pos + (nbytes * 2U))
  {
    return false;
  }
  for (uint32_t i = 0U; i < nbytes; i++)
  {
    uint32_t byte;
    if (!slcan_parse_hex(&line[pos + (i * 2U)], 2U, &byte))
    {
      return false;
    }
    data[i] = (uint8_t)byte;
  }

  header.d64                     = 0U;
  header.b.identifier            = id;
  header.b.identifier_type       = ext ? HAL_FDCAN_ID_EXTENDED : HAL_FDCAN_ID_STANDARD;
  header.b.frame_type            = rtr ? HAL_FDCAN_FRAME_REMOTE : HAL_FDCAN_FRAME_DATA;
  header.b.data_length           = (hal_fdcan_data_length_code_t)dlc;
  header.b.frame_format          = fd ? HAL_FDCAN_HEADER_FRAME_FORMAT_FD_CAN : HAL_FDCAN_HEADER_FRAME_FORMAT_CAN;
  header.b.bit_rate_switch       = brs ? HAL_FDCAN_BIT_RATE_SWITCH_ON : HAL_FDCAN_BIT_RATE_SWITCH_OFF;
  header.b.error_state_indicator = HAL_FDCAN_ERROR_STATE_IND_ACTIVE;
  header.b.event_fifo_control    = HAL_FDCAN_TX_EVENTS_FIFO_DISCARD;

  return HAL_FDCAN_ReqTransmitMsgFromFIFOQ(slcan_fdcan, &header, data) == HAL_OK;
}

static void slcan_reply(const char *s)
{
  slcan_usb_write(s, strlen(s));
}

static void slcan_handle_line(const char *line, uint32_t len)
{
  bool ok = true;
  char arg = (len > 1U) ? line[1] : '\0';

  switch (line[0])
  {
    case 'S':
      ok = !slcan_is_open && (len == 2U) && (arg >= '0') && (arg <= '9');
      if (ok)
      {
        slcan_nominal_idx = (uint8_t)(arg - '0');
      }
      break;

    case 'Y':
    case 'y':
      ok = !slcan_is_open && (len == 2U) && (arg >= '0') && (arg <= '9')
           && (data_timing[arg - '0'].prescaler != 0U);
      if (ok)
      {
        slcan_data_idx = (uint8_t)(arg - '0');
      }
      break;

    case 'O':
      ok = slcan_can_open(slcan_mode);
      break;

    case 'L':
      ok = slcan_can_open(HAL_FDCAN_MODE_BUS_MONITORING);
      break;

    case 'C':
      slcan_can_close();
      break;

    case 'M':
    case 'm':
      /* Two characters: CANable mode select, otherwise Lawicel acceptance mask (ignored) */
      if (len == 2U)
      {
        static const hal_fdcan_mode_t modes[4] =
        {
          HAL_FDCAN_MODE_NORMAL, HAL_FDCAN_MODE_BUS_MONITORING,
          HAL_FDCAN_MODE_EXTERNAL_LOOPBACK, HAL_FDCAN_MODE_INTERNAL_LOOPBACK
        };
        ok = !slcan_is_open && (arg >= '0') && (arg <= '3');
        if (ok)
        {
          slcan_mode = modes[arg - '0'];
        }
      }
      break;

    case 'A':
    case 'a':
      ok = !slcan_is_open && (len == 2U) && ((arg == '0') || (arg == '1'));
      if (ok)
      {
        slcan_auto_retransmit = (arg == '1');
      }
      break;

    case 'Z':
    case 'z':
      ok = (len == 2U) && ((arg == '0') || (arg == '1'));
      if (ok)
      {
        slcan_timestamps = (arg == '1');
      }
      break;

    case 'V':
      slcan_reply("V1013\r");
      return;

    case 'v':
      slcan_reply("vSTM32C5-SLCAN\r");
      return;

    case 'N':
      slcan_reply("NC542\r");
      return;

    case 'F':
      slcan_reply("F00\r");
      return;

    case 'X':
    case 'W':
    case 'U':
    case 'Q':
      break;

    case 't':
    case 'T':
    case 'r':
    case 'R':
    case 'd':
    case 'D':
    case 'b':
    case 'B':
      ok = slcan_transmit(line, len);
      break;

    default:
      ok = false;
      break;
  }

  slcan_reply(ok ? "\r" : "\a");
}

static uint32_t slcan_format_frame(const slcan_frame_t *frame, char *out)
{
  uint32_t pos = 0U;
  uint32_t id_digits = ((frame->flags & SLCAN_FLAG_EXT) != 0U) ? 8U : 3U;
  char cmd;

  if ((frame->flags & SLCAN_FLAG_FD) != 0U)
  {
    cmd = ((frame->flags & SLCAN_FLAG_BRS) != 0U) ? 'b' : 'd';
  }
  else
  {
    cmd = ((frame->flags & SLCAN_FLAG_RTR) != 0U) ? 'r' : 't';
  }
  if ((frame->flags & SLCAN_FLAG_EXT) != 0U)
  {
    cmd = (char)(cmd - ('a' - 'A'));
  }
  out[pos++] = cmd;

  for (uint32_t i = id_digits; i > 0U; i--)
  {
    out[pos++] = hex_chars[(frame->id >> ((i - 1U) * 4U)) & 0xFU];
  }

  out[pos++] = hex_chars[frame->dlc & 0xFU];

  if ((frame->flags & SLCAN_FLAG_RTR) == 0U)
  {
    for (uint32_t i = 0U; i < dlc_to_len[frame->dlc & 0xFU]; i++)
    {
      out[pos++] = hex_chars[frame->data[i] >> 4];
      out[pos++] = hex_chars[frame->data[i] & 0xFU];
    }
  }

  if (slcan_timestamps)
  {
    for (uint32_t i = 4U; i > 0U; i--)
    {
      out[pos++] = hex_chars[(frame->timestamp >> ((i - 1U) * 4U)) & 0xFU];
    }
  }

  out[pos++] = '\r';
  return pos;
}

/******************************************************************************/
/* Tasks                                                                      */
/******************************************************************************/
static void slcan_usb_rx_task(void *argument)
{
  static uint8_t rx_buf[64];
  static char line[SLCAN_LINE_MAX];
  uint32_t len = 0U;
  bool overflow = false;

  UNUSED(argument);

  for (;;)
  {
    uint32_t actual = 0U;

    if (!usb_link_read(rx_buf, sizeof(rx_buf), &actual))
    {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    for (uint32_t i = 0U; i < actual; i++)
    {
      char c = (char)rx_buf[i];

      if ((c == '\r') || (c == '\n'))
      {
        if (overflow)
        {
          slcan_reply("\a");
        }
        else if (len > 0U)
        {
          line[len] = '\0';
          slcan_handle_line(line, len);
        }
        len = 0U;
        overflow = false;
      }
      else if (len < (SLCAN_LINE_MAX - 1U))
      {
        line[len++] = c;
      }
      else
      {
        overflow = true;
      }
    }
  }
}

static void slcan_can_rx_task(void *argument)
{
  static char tx_buf[SLCAN_USB_TX_BUF_SIZE];
  slcan_frame_t frame;

  UNUSED(argument);

  for (;;)
  {
    uint32_t len = 0U;

    (void)xQueueReceive(slcan_rx_queue, &frame, portMAX_DELAY);

    /* Batch as many queued frames as fit into one USB transfer */
    do
    {
      len += slcan_format_frame(&frame, &tx_buf[len]);
    } while (((len + SLCAN_LINE_MAX) <= sizeof(tx_buf))
             && (xQueueReceive(slcan_rx_queue, &frame, 0) == pdTRUE));

    slcan_usb_write(tx_buf, len);
  }
}

void slcan_init(hal_fdcan_handle_t *hfdcan)
{
  slcan_fdcan = hfdcan;
  slcan_rx_queue = xQueueCreate(SLCAN_RX_QUEUE_LEN, sizeof(slcan_frame_t));
  usb_link_init();

  if ((hfdcan == NULL) || (slcan_rx_queue == NULL))
  {
    return;
  }

  /* 24 MHz HSE straight into the bit timing logic */
  (void)HAL_FDCAN_SetClockDivider(hfdcan, HAL_FDCAN_CLOCK_DIV_1);

  (void)HAL_FDCAN_RegisterRxFifo0Callback(hfdcan, slcan_fdcan_rx_fifo0_cb);
  (void)HAL_FDCAN_EnableInterrupts(hfdcan, HAL_FDCAN_IT_RX_FIFO_0_NEW_MSG);
  (void)HAL_FDCAN_EnableInterruptLines(hfdcan, HAL_FDCAN_IT_LINE_0);

  /* The ISR uses FreeRTOS FromISR APIs: priority must be >= configMAX_SYSCALL_INTERRUPT_PRIORITY (5) */
  HAL_CORTEX_NVIC_SetPriority(FDCAN1_IT0_IRQn, HAL_CORTEX_NVIC_PREEMP_PRIORITY_7, HAL_CORTEX_NVIC_SUB_PRIORITY_0);

  (void)xTaskCreate(slcan_usb_rx_task, "slcan_usb", SLCAN_TASK_STACK, NULL, SLCAN_TASK_PRIO, NULL);
  (void)xTaskCreate(slcan_can_rx_task, "slcan_can", SLCAN_TASK_STACK, NULL, SLCAN_TASK_PRIO, NULL);
}
