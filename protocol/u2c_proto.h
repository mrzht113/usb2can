/*
 * U2C (USB-to-CAN) binary protocol, version 1.0
 *
 * Shared by the STM32 firmware (C) and the CAN View host (C++).
 * Specification: U2C_PROTOCOL.md in the same directory.
 *
 * All multi-byte fields are little-endian. Structures are byte packed.
 * Compatibility rules:
 *   - new fields are only ever appended to the end of a payload;
 *     receivers must accept payloads longer than the structure they know
 *   - unknown packet types are ignored by the host, and answered with
 *     U2C_ST_UNSUPPORTED by the device
 *   - U2C_PROTO_VERSION_MAJOR changes only for incompatible changes
 */
#ifndef U2C_PROTO_H
#define U2C_PROTO_H

#include <stdint.h>

#define U2C_PROTO_VERSION_MAJOR 1U
#define U2C_PROTO_VERSION_MINOR 0U
#define U2C_PROTO_VERSION       ((U2C_PROTO_VERSION_MAJOR << 8) | U2C_PROTO_VERSION_MINOR)

/* ------------------------------------------------------------------------ */
/* Packet framing                                                           */
/*   SOF | type | seq | flags | len(2) | payload(len) | crc16(2)           */
/*   crc16: CRC-16/CCITT-FALSE over type..end of payload                    */
/* ------------------------------------------------------------------------ */
#define U2C_SOF             0xA5U
#define U2C_HEADER_SIZE     6U
#define U2C_CRC_SIZE        2U
#define U2C_OVERHEAD        (U2C_HEADER_SIZE + U2C_CRC_SIZE)
#define U2C_MAX_PAYLOAD     1024U /* protocol limit, a device may report less in INFO */

/* Host -> device */
#define U2C_CMD_GET_INFO         0x01U /* -> U2C_EVT_INFO                          */
#define U2C_CMD_SET_BITTIMING    0x02U /* u2c_bittiming_req_t -> ACK + actual timing */
#define U2C_CMD_OPEN             0x03U /* u2c_open_req_t -> ACK                     */
#define U2C_CMD_CLOSE            0x04U /* u2c_channel_req_t -> ACK                  */
#define U2C_CMD_GET_STATUS       0x05U /* u2c_channel_req_t -> U2C_EVT_STATUS       */
#define U2C_CMD_TX_FRAMES        0x10U /* frame records, results in U2C_EVT_TX_EVENTS */
#define U2C_CMD_ENTER_BOOTLOADER 0x7EU /* reserved for firmware upgrade            */
#define U2C_CMD_PING             0x7FU /* any payload -> U2C_EVT_PONG, same payload */

/* Device -> host */
#define U2C_EVT_ACK              0x80U /* u2c_ack_t [+ command specific data]      */
#define U2C_EVT_INFO             0x81U /* u2c_info_t                                */
#define U2C_EVT_RX_FRAMES        0x90U /* frame records                             */
#define U2C_EVT_TX_EVENTS        0x91U /* u2c_tx_event_t records                    */
#define U2C_EVT_STATUS           0x92U /* u2c_status_t                              */
#define U2C_EVT_PONG             0xFFU

/* Command status in u2c_ack_t */
#define U2C_ST_OK                0U
#define U2C_ST_UNSUPPORTED       1U
#define U2C_ST_INVALID_PARAM     2U
#define U2C_ST_BAD_STATE         3U /* e.g. bit timing change while the channel is open */
#define U2C_ST_BAD_CHANNEL       4U
#define U2C_ST_HW_ERROR          5U
#define U2C_ST_BAD_LENGTH        6U

/* Feature bits in u2c_info_t.features */
#define U2C_FEAT_CANFD           (1UL << 0)
#define U2C_FEAT_TX_EVENTS       (1UL << 1) /* per frame transmit confirmation     */
#define U2C_FEAT_HW_TIMESTAMP    (1UL << 2) /* microsecond device timestamps       */
#define U2C_FEAT_LISTEN_ONLY     (1UL << 3)
#define U2C_FEAT_LOOPBACK        (1UL << 4)
#define U2C_FEAT_RAW_BITTIMING   (1UL << 5)
#define U2C_FEAT_AUTO_RETX_CTRL  (1UL << 6)
#define U2C_FEAT_BUS_STATUS      (1UL << 7)
#define U2C_FEAT_BOOTLOADER      (1UL << 8)
#define U2C_FEAT_OTA             (1UL << 9) /* firmware update, see U2C2_PROTOCOL.md */
#define U2C_FEAT_RS485           (1UL << 10) /* reserved: RS485 port, U2C2_REQ_SET_BUS_CONFIG */
#define U2C_FEAT_ETHERCAT        (1UL << 11) /* reserved: EtherCAT, U2C2_REQ_SET_BUS_CONFIG   */
#define U2C_FEAT_BUS_ERRORS      (1UL << 12) /* U2C v2 BUS_ERROR records (error frames)       */

/* Channel modes in u2c_open_req_t.mode */
#define U2C_MODE_NORMAL          0U
#define U2C_MODE_LISTEN_ONLY     1U
#define U2C_MODE_LOOPBACK_INT    2U /* internal loopback, nothing on the bus  */
#define U2C_MODE_LOOPBACK_EXT    3U /* frames go to the bus and are received back */

/* Flags in u2c_open_req_t.flags */
#define U2C_OPEN_FD              0x01U /* enable CAN FD frames                  */
#define U2C_OPEN_NO_AUTO_RETX    0x02U /* one-shot transmission                 */
#define U2C_OPEN_TX_EVENTS       0x04U /* report every transmitted frame        */

/* Flags in u2c_bittiming_req_t.flags */
#define U2C_BT_RAW               0x01U /* use nominal_raw / data_raw as given   */

/* Flags in u2c_frame_t.flags */
#define U2C_FRAME_EXT            0x01U
#define U2C_FRAME_RTR            0x02U
#define U2C_FRAME_FD             0x04U
#define U2C_FRAME_BRS            0x08U
#define U2C_FRAME_ESI            0x10U
/* Device -> host only: the frame was transmitted by the protocol node running on the
 * adapter itself (CANopen / Cyphal), reported so the host can show it as outgoing. */
#define U2C_FRAME_SELF           0x20U

/* Transmit results in u2c_tx_event_t.status */
#define U2C_TX_SENT              0U /* transmitted and acknowledged on the bus  */
#define U2C_TX_QUEUE_FULL        1U
#define U2C_TX_NOT_OPEN          2U
#define U2C_TX_INVALID           3U
#define U2C_TX_ABORTED           4U /* channel closed or bus-off before sending */
#define U2C_TX_LISTEN_ONLY       5U

/* Bus states in u2c_status_t.state */
#define U2C_BUS_STOPPED          0U
#define U2C_BUS_ERROR_ACTIVE     1U
#define U2C_BUS_ERROR_WARNING    2U
#define U2C_BUS_ERROR_PASSIVE    3U
#define U2C_BUS_OFF              4U

/* Protocol error codes (u2c_status_t.last_error, u2c2_bus_error_rec_t.code) */
#define U2C_ERR_NONE             0U
#define U2C_ERR_STUFF            1U
#define U2C_ERR_FORM             2U
#define U2C_ERR_ACK              3U
#define U2C_ERR_BIT1             4U /* sent recessive, read dominant */
#define U2C_ERR_BIT0             5U /* sent dominant, read recessive */
#define U2C_ERR_CRC              6U

#if defined(_MSC_VER)
#pragma pack(push, 1)
#define U2C_PACKED
#else
#define U2C_PACKED __attribute__((packed))
#endif

typedef struct U2C_PACKED
{
  uint8_t  sof;
  uint8_t  type;
  uint8_t  seq;   /* host sequence number, echoed in the reply; events use a device counter */
  uint8_t  flags; /* reserved, 0 */
  uint16_t len;   /* payload length */
} u2c_header_t;

typedef struct U2C_PACKED
{
  uint16_t prescaler;
  uint16_t seg1; /* prop + phase 1, in time quanta */
  uint16_t seg2;
  uint16_t sjw;
} u2c_timing_t;

typedef struct U2C_PACKED
{
  uint16_t     proto_version;    /* U2C_PROTO_VERSION                    */
  uint16_t     fw_version;       /* major << 8 | minor                   */
  uint16_t     hw_version;
  uint8_t      channel_count;
  uint8_t      tx_queue_depth;   /* frames the device can buffer per channel */
  uint32_t     features;         /* U2C_FEAT_*                           */
  uint32_t     can_clock_hz;
  uint32_t     max_nominal_bitrate;
  uint32_t     max_data_bitrate;
  uint16_t     max_payload;      /* largest payload the device accepts   */
  uint16_t     reserved;
  char         serial[16];       /* zero padded                          */
  char         name[24];         /* zero padded                          */
} u2c_info_t;

typedef struct U2C_PACKED
{
  uint8_t      channel;
  uint8_t      flags;            /* U2C_BT_*                             */
  uint16_t     nominal_sp;       /* sample point in 1/1000, 0 = default 875 */
  uint32_t     nominal_bitrate;
  uint32_t     data_bitrate;     /* 0 = classic CAN only                 */
  uint16_t     data_sp;          /* 0 = default 750                      */
  uint16_t     reserved;
  u2c_timing_t nominal_raw;      /* used with U2C_BT_RAW                 */
  u2c_timing_t data_raw;
} u2c_bittiming_req_t;

typedef struct U2C_PACKED
{
  uint8_t      cmd;              /* command being answered               */
  uint8_t      status;           /* U2C_ST_*                             */
  uint16_t     reserved;
} u2c_ack_t;

/* Extra data after u2c_ack_t for U2C_CMD_SET_BITTIMING */
typedef struct U2C_PACKED
{
  u2c_timing_t nominal;
  u2c_timing_t data;
  uint32_t     nominal_bitrate;  /* actual rates produced by the timing  */
  uint32_t     data_bitrate;
  uint16_t     nominal_sp;
  uint16_t     data_sp;
} u2c_bittiming_result_t;

typedef struct U2C_PACKED
{
  uint8_t      channel;
  uint8_t      mode;             /* U2C_MODE_*                           */
  uint8_t      flags;            /* U2C_OPEN_*                           */
  uint8_t      reserved;
} u2c_open_req_t;

typedef struct U2C_PACKED
{
  uint8_t      channel;
} u2c_channel_req_t;

/* Frame record: header followed by u2c_dlc_to_len(dlc) data bytes (none for RTR) */
typedef struct U2C_PACKED
{
  uint32_t     id;               /* 11 or 29 bit identifier              */
  uint8_t      flags;            /* U2C_FRAME_*                          */
  uint8_t      channel;
  uint8_t      dlc;              /* 0..15                                */
  uint8_t      handle;           /* host tag for transmit events, 0 in RX */
  uint32_t     timestamp_us;     /* device time, 0 in host -> device     */
} u2c_frame_t;

typedef struct U2C_PACKED
{
  uint8_t      channel;
  uint8_t      handle;
  uint8_t      status;           /* U2C_TX_*                             */
  uint8_t      reserved;
  uint32_t     timestamp_us;
} u2c_tx_event_t;

typedef struct U2C_PACKED
{
  uint8_t      channel;
  uint8_t      state;            /* U2C_BUS_*                            */
  uint8_t      tec;
  uint8_t      rec;
  uint8_t      last_error;       /* 0 none, 1 stuff, 2 form, 3 ack, 4 bit1, 5 bit0, 6 crc */
  uint8_t      data_last_error;
  uint16_t     reserved;
  uint32_t     rx_frames;
  uint32_t     tx_frames;
  uint32_t     rx_overruns;
  uint32_t     tx_dropped;
  uint32_t     timestamp_us;
} u2c_status_t;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif

static inline uint32_t u2c_dlc_to_len(uint32_t dlc)
{
  static const uint8_t table[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 20, 24, 32, 48, 64};
  return table[dlc & 0x0FU];
}

static inline uint32_t u2c_frame_data_len(const u2c_frame_t *f)
{
  return ((f->flags & U2C_FRAME_RTR) != 0U) ? 0U : u2c_dlc_to_len(f->dlc);
}

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no xorout */
static inline uint16_t u2c_crc16(uint16_t crc, const uint8_t *data, uint32_t len)
{
  for (uint32_t i = 0U; i < len; i++)
  {
    crc ^= (uint16_t)((uint16_t)data[i] << 8);
    for (uint32_t b = 0U; b < 8U; b++)
    {
      crc = ((crc & 0x8000U) != 0U) ? (uint16_t)((crc << 1) ^ 0x1021U) : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

#endif /* U2C_PROTO_H */
