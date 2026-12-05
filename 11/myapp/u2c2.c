#include "u2c2.h"
#include "can_core.h"
#include "u2c2_proto.h"
#include "usb_vendor.h"
#include "ota_app.h"
#include "fw_version.h"
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"

/*
 * U2C v2 device side.
 *
 *   EP0 vendor requests  IN requests answered in the USB interrupt, OUT requests
 *                        (commands) handed to the command task
 *   bulk OUT task        frame records -> can_core_submit()
 *   bulk IN task         can_core events -> records, batched per transfer
 */

#define U2C2_EVQ_LEN          32U
#define U2C2_TASK_STACK       256U
#define U2C2_TASK_PRIO        9U
#define U2C2_POLL_MS          100U
#define U2C2_CMD_MAX          256U /* OTA_WRITE: offset + 240 data bytes */

static TaskHandle_t u2c2_cmd_task_handle;

/* Command handed from the USB interrupt to the command task */
static uint8_t u2c2_cmd_request;
static uint16_t u2c2_cmd_value;
static uint8_t u2c2_cmd_data[U2C2_CMD_MAX];
static uint32_t u2c2_cmd_len;
static volatile u2c2_result_t u2c2_result;

/* Stream configuration */
static volatile uint32_t u2c2_in_size;
static volatile uint16_t u2c2_in_latency_us;
static volatile uint16_t u2c2_status_period_ms = 1000U;

/* The FDCAN message marker is 8 bits, host handles are 16 bits */
static uint16_t u2c2_handle_map[256];
static uint8_t u2c2_next_marker;

/******************************************************************************/
/* EP0 requests (interrupt context)                                           */
/******************************************************************************/
static int32_t u2c2_request_in(uint8_t request, uint16_t value, uint8_t *buf, uint32_t max_len)
{
  UNUSED(value);

  switch (request)
  {
    case U2C2_REQ_GET_INFO:
    {
      u2c2_info_t info;

      memset(&info, 0, sizeof(info));
      info.proto_version = U2C2_PROTO_VERSION;
      info.fw_version = APP_FW_VERSION;
      info.hw_version = APP_HW_VERSION;
      info.channel_count = CAN_CORE_CHANNELS;
      info.features = U2C_FEAT_CANFD | U2C_FEAT_TX_EVENTS | U2C_FEAT_HW_TIMESTAMP | U2C_FEAT_LISTEN_ONLY | U2C_FEAT_BUS_ERRORS
                      | U2C_FEAT_LOOPBACK | U2C_FEAT_RAW_BITTIMING | U2C_FEAT_AUTO_RETX_CTRL | U2C_FEAT_BUS_STATUS
                      | (FW_RELEASE ? U2C_FEAT_OTA : 0U);
      info.can_clock_hz = can_core_clock_hz();
      info.max_nominal_bitrate = 1000000U;
      info.max_data_bitrate = 8000000U;
      info.tx_credits = CAN_CORE_TXQ_LEN;
      info.max_in_transfer = usb_vendor_max_transfer();
      info.max_out_transfer = usb_vendor_max_transfer();
      info.timestamp_hz = 1000000U;
      usb_vendor_serial(info.serial);
      strncpy(info.name, APP_NAME, sizeof(info.name) - 1U);
      memcpy(buf, &info, sizeof(info));
      return (int32_t)sizeof(info);
    }

    case U2C2_REQ_GET_BITTIMING:
      can_core_get_bittiming((u2c_bittiming_result_t *)buf);
      return (int32_t)sizeof(u2c_bittiming_result_t);

    case U2C2_REQ_GET_STATUS:
      can_core_fill_status((u2c_status_t *)buf);
      return (int32_t)sizeof(u2c_status_t);

    case U2C2_REQ_GET_RESULT:
      memcpy(buf, (const void *)&u2c2_result, sizeof(u2c2_result_t));
      return (int32_t)sizeof(u2c2_result_t);

    case U2C2_REQ_OTA_INFO:
      ota_app_info((u2c2_ota_info_t *)buf);
      return (int32_t)sizeof(u2c2_ota_info_t);

    case U2C2_REQ_GET_TIME:
    {
      uint64_t now = can_core_now_us64();
      memcpy(buf, &now, sizeof(now));
      return (int32_t)sizeof(now);
    }

    default:
      UNUSED(max_len);
      return -1;
  }
}

static bool u2c2_request_out(uint8_t request, uint16_t value, const uint8_t *data, uint32_t len)
{
  BaseType_t woken = pdFALSE;
  uint32_t need;

  switch (request)
  {
    case U2C2_REQ_SET_BITTIMING:   need = sizeof(u2c_bittiming_req_t); break;
    case U2C2_REQ_OPEN:            need = sizeof(u2c_open_req_t); break;
    case U2C2_REQ_SET_STREAM:      need = sizeof(u2c2_stream_t); break;
    case U2C2_REQ_OTA_BEGIN:       need = sizeof(u2c2_ota_begin_t); break;
    case U2C2_REQ_OTA_WRITE:       need = sizeof(u2c2_ota_write_t) + 16U; break;
    case U2C2_REQ_CLOSE:
    case U2C2_REQ_OTA_FINISH:
    case U2C2_REQ_OTA_CONFIRM:
    case U2C2_REQ_REBOOT:
    case U2C2_REQ_ENTER_BOOTLOADER: need = 0U; break;
    default:                       return false;
  }
  /* One command at a time; a malformed one is stalled */
  if ((len < need) || (len > U2C2_CMD_MAX) || (u2c2_result.busy != 0U))
  {
    return false;
  }

  memcpy(u2c2_cmd_data, data, len);
  u2c2_cmd_len = len;
  u2c2_cmd_request = request;
  u2c2_cmd_value = value;
  u2c2_result.request = request;
  u2c2_result.status = U2C_ST_OK;
  u2c2_result.busy = 1U;
  u2c2_result.sequence++;

  vTaskNotifyGiveFromISR(u2c2_cmd_task_handle, &woken);
  portYIELD_FROM_ISR(woken);
  return true;
}

static const usb_vendor_callbacks_t u2c2_callbacks =
{
  u2c2_request_in,
  u2c2_request_out
};

/******************************************************************************/
/* Command task                                                               */
/******************************************************************************/
static void u2c2_cmd_task(void *argument)
{
  UNUSED(argument);

  for (;;)
  {
    uint8_t status = U2C_ST_OK;
    bool reboot = false;

    /* Also the watchdog / trial confirmation tick: this task never blocks on USB */
    ota_app_poll(usb_vendor_configured());
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(U2C2_POLL_MS)) == 0U)
    {
      continue;
    }

    switch (u2c2_cmd_request)
    {
      case U2C2_REQ_SET_BITTIMING:
      {
        u2c_bittiming_req_t req;
        memcpy(&req, u2c2_cmd_data, sizeof(req));
        req.channel = (uint8_t)u2c2_cmd_value;
        status = can_core_set_bittiming(&req, NULL);
        break;
      }

      case U2C2_REQ_OPEN:
      {
        u2c_open_req_t req;
        memcpy(&req, u2c2_cmd_data, sizeof(req));
        if (u2c2_cmd_value >= CAN_CORE_CHANNELS)
        {
          status = U2C_ST_BAD_CHANNEL;
        }
        else
        {
          u2c2_next_marker = 0U;
          status = can_core_open(req.mode, req.flags);
        }
        break;
      }

      case U2C2_REQ_CLOSE:
        if (u2c2_cmd_value >= CAN_CORE_CHANNELS)
        {
          status = U2C_ST_BAD_CHANNEL;
        }
        else
        {
          can_core_close();
        }
        break;

      case U2C2_REQ_SET_STREAM:
      {
        u2c2_stream_t s;
        memcpy(&s, u2c2_cmd_data, sizeof(s));
        u2c2_in_size = ((s.in_transfer_size == 0U) || (s.in_transfer_size > usb_vendor_max_transfer()))
                       ? usb_vendor_max_transfer() : U2C2_ALIGN(s.in_transfer_size);
        if (u2c2_in_size < 64U)
        {
          u2c2_in_size = 64U;
        }
        u2c2_in_latency_us = s.in_latency_us;
        u2c2_status_period_ms = (s.status_period_ms == 0U) ? 1000U : s.status_period_ms;
        break;
      }

      case U2C2_REQ_OTA_BEGIN:
      {
        u2c2_ota_begin_t req;
        memcpy(&req, u2c2_cmd_data, sizeof(req));
        status = ota_app_begin(&req);
        break;
      }

      case U2C2_REQ_OTA_WRITE:
      {
        u2c2_ota_write_t hdr;
        memcpy(&hdr, u2c2_cmd_data, sizeof(hdr));
        status = ota_app_write(hdr.offset, &u2c2_cmd_data[sizeof(hdr)], u2c2_cmd_len - sizeof(hdr));
        break;
      }

      case U2C2_REQ_OTA_FINISH:
        status = ota_app_finish();
        break;

      case U2C2_REQ_OTA_CONFIRM:
        status = ota_app_confirm();
        break;

      case U2C2_REQ_REBOOT:
        can_core_close();
        reboot = true;
        break;

      default: /* U2C2_REQ_ENTER_BOOTLOADER: updates go through OTA_* instead */
        status = U2C_ST_UNSUPPORTED;
        break;
    }

    u2c2_result.status = status;
    u2c2_result.busy = 0U;

    if (reboot)
    {
      /* Give the host time to read the result, then let the bootloader run */
      vTaskDelay(pdMS_TO_TICKS(200));
      NVIC_SystemReset();
    }
  }
}

/******************************************************************************/
/* Bulk OUT: frames to send                                                   */
/******************************************************************************/
static void u2c2_out_task(void *argument)
{
  UNUSED(argument);

  for (;;)
  {
    const uint8_t *data;
    uint32_t len;
    uint32_t pos = 0U;

    if (!usb_vendor_configured() || !usb_vendor_read(&data, &len))
    {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    while (pos + sizeof(u2c2_rec_t) <= len)
    {
      u2c2_rec_t rec;

      memcpy(&rec, &data[pos], sizeof(rec));
      if ((rec.length < sizeof(u2c2_rec_t)) || (pos + rec.length > len))
      {
        break; /* malformed batch: drop the rest */
      }

      if ((rec.type == U2C2_REC_FRAME) && (rec.length >= sizeof(u2c2_frame_rec_t)))
      {
        u2c2_frame_rec_t fr;
        can_core_frame_t item;
        uint32_t dlen;

        memcpy(&fr, &data[pos], sizeof(fr));
        dlen = ((fr.flags & U2C_FRAME_RTR) != 0U) ? 0U : u2c_dlc_to_len(fr.dlc);
        if (sizeof(fr) + dlen <= rec.length)
        {
          const uint8_t marker = u2c2_next_marker++;

          u2c2_handle_map[marker] = fr.handle;
          item.hdr.id = fr.id;
          item.hdr.flags = fr.flags;
          item.hdr.channel = rec.channel;
          item.hdr.dlc = fr.dlc;
          item.hdr.handle = marker;
          item.hdr.timestamp_us = 0U;
          memcpy(item.data, &data[pos + sizeof(fr)], dlen);
          can_core_submit(&item);
        }
      }
      pos += rec.length;
    }
  }
}

/******************************************************************************/
/* Bulk IN: received frames, transmit events, status, time sync               */
/******************************************************************************/
static uint32_t u2c2_put_bus_error(uint8_t *buf);

static uint32_t u2c2_put_event(uint8_t *buf, const can_core_event_t *ev)
{
  if (ev->kind == CAN_CORE_EV_BUS_ERROR)
  {
    return u2c2_put_bus_error(buf);   /* 0 if the periodic poll already took them */
  }
  if (ev->kind == CAN_CORE_EV_RX)
  {
    const u2c_frame_t *h = &ev->u.frame.hdr;
    const uint32_t size = u2c2_frame_rec_size(h->flags, h->dlc);
    const uint32_t dlen = ((h->flags & U2C_FRAME_RTR) != 0U) ? 0U : u2c_dlc_to_len(h->dlc);
    u2c2_frame_rec_t fr;

    fr.hdr.type = U2C2_REC_FRAME;
    fr.hdr.channel = h->channel;
    fr.hdr.length = (uint16_t)size;
    fr.id = h->id;
    fr.flags = h->flags;
    fr.dlc = h->dlc;
    fr.handle = 0U;
    fr.timestamp_us = h->timestamp_us;
    memcpy(buf, &fr, sizeof(fr));
    memcpy(&buf[sizeof(fr)], ev->u.frame.data, dlen);
    memset(&buf[sizeof(fr) + dlen], 0, size - sizeof(fr) - dlen);
    return size;
  }
  else
  {
    u2c2_tx_event_rec_t te;

    te.hdr.type = U2C2_REC_TX_EVENT;
    te.hdr.channel = ev->u.tx.channel;
    te.hdr.length = sizeof(te);
    te.handle = u2c2_handle_map[ev->u.tx.handle];
    te.status = ev->u.tx.status;
    te.reserved = 0U;
    te.timestamp_us = ev->u.tx.timestamp_us;
    te.credits = (uint16_t)can_core_tx_free();
    te.reserved2 = 0U;
    memcpy(buf, &te, sizeof(te));
    return sizeof(te);
  }
}

static uint32_t u2c2_put_bus_error(uint8_t *buf)
{
  can_core_bus_error_t e;
  u2c2_bus_error_rec_t r;

  if (!can_core_take_bus_error(&e))
  {
    return 0U;
  }
  r.hdr.type = U2C2_REC_BUS_ERROR;
  r.hdr.channel = 0U;
  r.hdr.length = sizeof(r);
  r.code = e.code;
  r.flags = e.flags;
  r.state = e.state;
  r.tec = e.tec;
  r.rec = e.rec;
  r.reserved = 0U;
  r.count = e.count;
  r.timestamp_us = e.timestamp_us;
  r.total = e.total;
  memcpy(buf, &r, sizeof(r));
  return sizeof(r);
}

static uint32_t u2c2_event_size(const can_core_event_t *ev)
{
  if (ev->kind == CAN_CORE_EV_BUS_ERROR)
  {
    return sizeof(u2c2_bus_error_rec_t);
  }
  return (ev->kind == CAN_CORE_EV_RX) ? u2c2_frame_rec_size(ev->u.frame.hdr.flags, ev->u.frame.hdr.dlc)
                                      : sizeof(u2c2_tx_event_rec_t);
}

static uint32_t u2c2_put_status(uint8_t *buf)
{
  u2c2_status_rec_t sr;
  u2c2_time_sync_rec_t ts;

  sr.hdr.type = U2C2_REC_STATUS;
  sr.hdr.channel = 0U;
  sr.hdr.length = sizeof(sr);
  can_core_fill_status(&sr.status);

  ts.hdr.type = U2C2_REC_TIME_SYNC;
  ts.hdr.channel = 0U;
  ts.hdr.length = sizeof(ts);
  ts.reserved = 0U;
  ts.time_us = can_core_now_us64();

  memcpy(buf, &sr, sizeof(sr));
  memcpy(&buf[sizeof(sr)], &ts, sizeof(ts));
  return sizeof(sr) + sizeof(ts);
}

static void u2c2_in_task(void *argument)
{
  can_core_event_t ev;
  bool have_event = false;
  TickType_t last_poll = xTaskGetTickCount();
  uint32_t since_status = 0U;
  uint8_t last_state = U2C_BUS_STOPPED;

  UNUSED(argument);

  for (;;)
  {
    uint8_t *buf = usb_vendor_in_buffer();
    uint32_t cap = u2c2_in_size;
    uint32_t len = 0U;
    bool status_due = false;
    bool poll_due = false;

    if (!have_event)
    {
      have_event = can_core_event_get(&ev, pdMS_TO_TICKS(U2C2_POLL_MS));
    }

    /* Periodic work, also under full load */
    if ((xTaskGetTickCount() - last_poll) >= pdMS_TO_TICKS(U2C2_POLL_MS))
    {
      last_poll = xTaskGetTickCount();
      poll_due = true;
      since_status += U2C2_POLL_MS;
      can_core_poll();
      if (can_core_is_open())
      {
        u2c_status_t st;
        can_core_fill_status(&st);
        status_due = (st.state != last_state) || (since_status >= u2c2_status_period_ms);
        last_state = st.state;
      }
      else
      {
        last_state = U2C_BUS_STOPPED;
      }
    }

    if (buf == NULL)
    {
      have_event = false; /* not configured: nobody to deliver to */
      continue;
    }
    if ((cap == 0U) || (cap > usb_vendor_max_transfer()))
    {
      cap = usb_vendor_max_transfer();
    }

    if (status_due)
    {
      len += u2c2_put_status(&buf[len]);
      since_status = 0U;
    }
    /* Errors that came too soon after the last BUS_ERROR event: flushed here, at most one poll late */
    if (poll_due && can_core_is_open())
    {
      len += u2c2_put_bus_error(&buf[len]);
    }

    if (have_event)
    {
      const TickType_t latency = pdMS_TO_TICKS((u2c2_in_latency_us + 999U) / 1000U);
      const TickType_t start = xTaskGetTickCount();

      /* Fill the transfer; with a latency set, wait a little for more events */
      for (;;)
      {
        if (len + u2c2_event_size(&ev) > cap)
        {
          break; /* keep ev for the next transfer */
        }
        len += u2c2_put_event(&buf[len], &ev);
        have_event = false;

        TickType_t waited = xTaskGetTickCount() - start;
        if (!can_core_event_get(&ev, (waited < latency) ? (latency - waited) : 0))
        {
          break;
        }
        have_event = true;
      }
    }

    if (len > 0U)
    {
      (void)usb_vendor_write(len);
    }
  }
}

void u2c2_init(hal_fdcan_handle_t *hfdcan)
{
  ota_app_init();
  can_core_init(hfdcan, U2C2_EVQ_LEN);
  u2c2_in_size = usb_vendor_max_transfer();

  (void)xTaskCreate(u2c2_cmd_task, "u2c2_cmd", U2C2_TASK_STACK, NULL, U2C2_TASK_PRIO, &u2c2_cmd_task_handle);
  (void)xTaskCreate(u2c2_out_task, "u2c2_out", U2C2_TASK_STACK, NULL, U2C2_TASK_PRIO, NULL);
  (void)xTaskCreate(u2c2_in_task, "u2c2_in", U2C2_TASK_STACK, NULL, U2C2_TASK_PRIO, NULL);

  (void)usb_vendor_init(&u2c2_callbacks);
}
