#include "u2c.h"
#include "can_core.h"
#include "u2c_proto.h"
#include "usb_link.h"
#include <stdbool.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"

/*
 * U2C v1: framed packets over the USB CDC byte stream (see protocol/U2C_PROTOCOL.md).
 * The FDCAN channel itself lives in can_core.c.
 *
 *   usb rx task   parses host packets, runs commands, submits frames
 *   event task    packs received frames / transmit results into packets,
 *                 periodic status and can_core_poll()
 */

#define U2C_FW_VERSION        0x0100U
#define U2C_HW_VERSION        0x0001U
#define U2C_DEV_MAX_PAYLOAD   512U
#define U2C_EVQ_LEN           24U
#define U2C_TASK_STACK        256U /* words; packet buffers are static */
#define U2C_TASK_PRIO         9U
#define U2C_STATUS_PERIOD_MS  1000U
#define U2C_POLL_MS           100U

static uint8_t u2c_event_seq;

/******************************************************************************/
/* Packets                                                                    */
/******************************************************************************/
/* buf must hold U2C_OVERHEAD + len bytes, the payload is already at buf[U2C_HEADER_SIZE] */
static void u2c_send_packet(uint8_t *buf, uint8_t type, uint8_t seq, uint32_t len)
{
  uint16_t crc;

  buf[0] = U2C_SOF;
  buf[1] = type;
  buf[2] = seq;
  buf[3] = 0U;
  buf[4] = (uint8_t)len;
  buf[5] = (uint8_t)(len >> 8);
  crc = u2c_crc16(0xFFFFU, &buf[1], U2C_HEADER_SIZE - 1U + len);
  buf[U2C_HEADER_SIZE + len]      = (uint8_t)crc;
  buf[U2C_HEADER_SIZE + len + 1U] = (uint8_t)(crc >> 8);
  usb_link_write(buf, U2C_OVERHEAD + len);
}

/******************************************************************************/
/* Commands                                                                   */
/******************************************************************************/
static uint8_t u2c_reply_buf[U2C_OVERHEAD + U2C_DEV_MAX_PAYLOAD];

static void u2c_ack(uint8_t cmd, uint8_t seq, uint8_t status, const void *extra, uint32_t extra_len)
{
  u2c_ack_t *ack = (u2c_ack_t *)&u2c_reply_buf[U2C_HEADER_SIZE];

  ack->cmd = cmd;
  ack->status = status;
  ack->reserved = 0U;
  if (extra_len > 0U)
  {
    memcpy(&u2c_reply_buf[U2C_HEADER_SIZE + sizeof(u2c_ack_t)], extra, extra_len);
  }
  u2c_send_packet(u2c_reply_buf, U2C_EVT_ACK, seq, sizeof(u2c_ack_t) + extra_len);
}

static void u2c_fill_serial(char *serial)
{
  static const char hex[] = "0123456789ABCDEF";
  hal_device_uid_t uid;

  if (HAL_GetDeviceUniqueID(&uid) == HAL_OK)
  {
    /* 64 bits of the 96-bit UID as 16 hex digits */
    uint32_t words[2] = {uid.uid_0 ^ uid.uid_2, uid.uid_1};
    for (uint32_t i = 0U; i < 16U; i++)
    {
      serial[i] = hex[(words[i / 8U] >> (28U - ((i % 8U) * 4U))) & 0xFU];
    }
  }
}

static void u2c_cmd_get_info(uint8_t seq)
{
  u2c_info_t *info = (u2c_info_t *)&u2c_reply_buf[U2C_HEADER_SIZE];

  memset(info, 0, sizeof(*info));
  info->proto_version = U2C_PROTO_VERSION;
  info->fw_version = U2C_FW_VERSION;
  info->hw_version = U2C_HW_VERSION;
  info->channel_count = CAN_CORE_CHANNELS;
  info->tx_queue_depth = CAN_CORE_TXQ_LEN;
  info->features = U2C_FEAT_CANFD | U2C_FEAT_TX_EVENTS | U2C_FEAT_HW_TIMESTAMP | U2C_FEAT_LISTEN_ONLY
                   | U2C_FEAT_LOOPBACK | U2C_FEAT_RAW_BITTIMING | U2C_FEAT_AUTO_RETX_CTRL | U2C_FEAT_BUS_STATUS;
  info->can_clock_hz = can_core_clock_hz();
  info->max_nominal_bitrate = 1000000U;
  info->max_data_bitrate = 8000000U;
  info->max_payload = U2C_DEV_MAX_PAYLOAD;
  u2c_fill_serial(info->serial);
  strncpy(info->name, "STM32C5 U2C", sizeof(info->name) - 1U);
  u2c_send_packet(u2c_reply_buf, U2C_EVT_INFO, seq, sizeof(u2c_info_t));
}

static void u2c_cmd_set_bittiming(uint8_t seq, const uint8_t *payload, uint32_t len)
{
  u2c_bittiming_req_t req;
  u2c_bittiming_result_t res;
  uint8_t status;

  if (len < sizeof(req))
  {
    u2c_ack(U2C_CMD_SET_BITTIMING, seq, U2C_ST_BAD_LENGTH, NULL, 0U);
    return;
  }
  memcpy(&req, payload, sizeof(req));
  status = can_core_set_bittiming(&req, &res);
  u2c_ack(U2C_CMD_SET_BITTIMING, seq, status, &res, (status == U2C_ST_OK) ? sizeof(res) : 0U);
}

static void u2c_cmd_tx_frames(const uint8_t *payload, uint32_t len)
{
  uint32_t pos = 0U;

  while (pos + sizeof(u2c_frame_t) <= len)
  {
    can_core_frame_t item;
    uint32_t data_len;

    memcpy(&item.hdr, &payload[pos], sizeof(u2c_frame_t));
    data_len = u2c_frame_data_len(&item.hdr);
    if (pos + sizeof(u2c_frame_t) + data_len > len)
    {
      break; /* truncated record */
    }
    memcpy(item.data, &payload[pos + sizeof(u2c_frame_t)], data_len);
    pos += sizeof(u2c_frame_t) + data_len;
    can_core_submit(&item);
  }
}

static void u2c_handle_packet(uint8_t type, uint8_t seq, const uint8_t *payload, uint32_t len)
{
  switch (type)
  {
    case U2C_CMD_GET_INFO:
      u2c_cmd_get_info(seq);
      break;

    case U2C_CMD_SET_BITTIMING:
      u2c_cmd_set_bittiming(seq, payload, len);
      break;

    case U2C_CMD_OPEN:
    {
      u2c_open_req_t req;
      if (len < sizeof(req))
      {
        u2c_ack(type, seq, U2C_ST_BAD_LENGTH, NULL, 0U);
        break;
      }
      memcpy(&req, payload, sizeof(req));
      u2c_ack(type, seq, (req.channel >= CAN_CORE_CHANNELS) ? U2C_ST_BAD_CHANNEL : can_core_open(req.mode, req.flags), NULL, 0U);
      break;
    }

    case U2C_CMD_CLOSE:
      if ((len >= 1U) && (payload[0] >= CAN_CORE_CHANNELS))
      {
        u2c_ack(type, seq, U2C_ST_BAD_CHANNEL, NULL, 0U);
        break;
      }
      can_core_close();
      u2c_ack(type, seq, U2C_ST_OK, NULL, 0U);
      break;

    case U2C_CMD_GET_STATUS:
    {
      u2c_status_t *st = (u2c_status_t *)&u2c_reply_buf[U2C_HEADER_SIZE];
      can_core_fill_status(st);
      u2c_send_packet(u2c_reply_buf, U2C_EVT_STATUS, seq, sizeof(u2c_status_t));
      break;
    }

    case U2C_CMD_TX_FRAMES:
      u2c_cmd_tx_frames(payload, len); /* results arrive as TX events, no ACK */
      break;

    case U2C_CMD_PING:
      memcpy(&u2c_reply_buf[U2C_HEADER_SIZE], payload, len);
      u2c_send_packet(u2c_reply_buf, U2C_EVT_PONG, seq, len);
      break;

    default: /* includes U2C_CMD_ENTER_BOOTLOADER until a bootloader exists */
      u2c_ack(type, seq, U2C_ST_UNSUPPORTED, NULL, 0U);
      break;
  }
}

/******************************************************************************/
/* Tasks                                                                      */
/******************************************************************************/
static void u2c_usb_rx_task(void *argument)
{
  static uint8_t in[U2C_OVERHEAD + U2C_DEV_MAX_PAYLOAD + 64U];
  uint32_t in_len = 0U;

  UNUSED(argument);

  for (;;)
  {
    uint32_t actual = 0U;

    if (!usb_link_read(&in[in_len], 64U, &actual))
    {
      in_len = 0U;
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    in_len += actual;

    for (;;)
    {
      uint32_t drop = 0U;
      uint32_t plen;
      uint16_t crc;

      if (in_len == 0U)
      {
        break;
      }
      if (in[0] != U2C_SOF)
      {
        /* Resynchronise on the next start of frame */
        drop = 1U;
        while ((drop < in_len) && (in[drop] != U2C_SOF))
        {
          drop++;
        }
      }
      else if (in_len < U2C_HEADER_SIZE)
      {
        break;
      }
      else
      {
        plen = (uint32_t)in[4] | ((uint32_t)in[5] << 8);
        if (plen > U2C_DEV_MAX_PAYLOAD)
        {
          drop = 1U;
        }
        else if (in_len < U2C_OVERHEAD + plen)
        {
          break;
        }
        else
        {
          crc = u2c_crc16(0xFFFFU, &in[1], U2C_HEADER_SIZE - 1U + plen);
          if (crc == ((uint16_t)in[U2C_HEADER_SIZE + plen] | ((uint16_t)in[U2C_HEADER_SIZE + plen + 1U] << 8)))
          {
            u2c_handle_packet(in[1], in[2], &in[U2C_HEADER_SIZE], plen);
            drop = U2C_OVERHEAD + plen;
          }
          else
          {
            drop = 1U;
          }
        }
      }

      memmove(in, &in[drop], in_len - drop);
      in_len -= drop;
    }
  }
}

static void u2c_event_task(void *argument)
{
  static uint8_t rx_pkt[U2C_OVERHEAD + U2C_DEV_MAX_PAYLOAD];
  static uint8_t tx_pkt[U2C_OVERHEAD + U2C_DEV_MAX_PAYLOAD];
  static uint8_t st_pkt[U2C_OVERHEAD + sizeof(u2c_status_t)];
  can_core_event_t ev;
  TickType_t last_poll = xTaskGetTickCount();
  uint32_t since_status = 0U;
  uint8_t last_state = U2C_BUS_STOPPED;

  UNUSED(argument);

  for (;;)
  {
    uint32_t rx_len = 0U;
    uint32_t tx_len = 0U;

    if (can_core_event_get(&ev, pdMS_TO_TICKS(U2C_POLL_MS)))
    {
      /* Pack everything that is queued into as few USB packets as possible */
      do
      {
        if (ev.kind == CAN_CORE_EV_RX)
        {
          uint32_t size = sizeof(u2c_frame_t) + u2c_frame_data_len(&ev.u.frame.hdr);
          if (rx_len + size > U2C_DEV_MAX_PAYLOAD)
          {
            u2c_send_packet(rx_pkt, U2C_EVT_RX_FRAMES, u2c_event_seq++, rx_len);
            rx_len = 0U;
          }
          memcpy(&rx_pkt[U2C_HEADER_SIZE + rx_len], &ev.u.frame, size);
          rx_len += size;
        }
        else if (ev.kind == CAN_CORE_EV_BUS_ERROR)
        {
          can_core_bus_error_t unused;   /* U2C v1 has no error frame records */
          (void)can_core_take_bus_error(&unused);
        }
        else
        {
          if (tx_len + sizeof(u2c_tx_event_t) > U2C_DEV_MAX_PAYLOAD)
          {
            u2c_send_packet(tx_pkt, U2C_EVT_TX_EVENTS, u2c_event_seq++, tx_len);
            tx_len = 0U;
          }
          memcpy(&tx_pkt[U2C_HEADER_SIZE + tx_len], &ev.u.tx, sizeof(u2c_tx_event_t));
          tx_len += sizeof(u2c_tx_event_t);
        }
      } while (can_core_event_get(&ev, 0));

      if (rx_len > 0U)
      {
        u2c_send_packet(rx_pkt, U2C_EVT_RX_FRAMES, u2c_event_seq++, rx_len);
      }
      if (tx_len > 0U)
      {
        u2c_send_packet(tx_pkt, U2C_EVT_TX_EVENTS, u2c_event_seq++, tx_len);
      }
    }

    /* Periodic work, also under full load */
    if ((xTaskGetTickCount() - last_poll) >= pdMS_TO_TICKS(U2C_POLL_MS))
    {
      u2c_status_t *st = (u2c_status_t *)&st_pkt[U2C_HEADER_SIZE];

      last_poll = xTaskGetTickCount();
      since_status += U2C_POLL_MS;
      can_core_poll();

      if (!can_core_is_open())
      {
        last_state = U2C_BUS_STOPPED;
        continue;
      }
      can_core_fill_status(st);
      if ((st->state != last_state) || (since_status >= U2C_STATUS_PERIOD_MS))
      {
        u2c_send_packet(st_pkt, U2C_EVT_STATUS, u2c_event_seq++, sizeof(u2c_status_t));
        since_status = 0U;
      }
      last_state = st->state;
    }
  }
}

void u2c_init(hal_fdcan_handle_t *hfdcan)
{
  usb_link_init();
  can_core_init(hfdcan, U2C_EVQ_LEN);

  (void)xTaskCreate(u2c_usb_rx_task, "u2c_usb", U2C_TASK_STACK, NULL, U2C_TASK_PRIO, NULL);
  (void)xTaskCreate(u2c_event_task, "u2c_evt", U2C_TASK_STACK, NULL, U2C_TASK_PRIO, NULL);
}
