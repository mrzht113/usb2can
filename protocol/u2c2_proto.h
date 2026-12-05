/*
 * U2C v2: USB-native binding of the U2C protocol.
 *
 * Shared by the STM32 firmware (C) and the CAN View host (C++).
 * Specification: U2C2_PROTOCOL.md in the same directory.
 *
 *   EP0  vendor control requests to the interface : commands (open, bit timing, ...)
 *   EP1 OUT bulk                                   : CAN frame records to transmit
 *   EP1 IN  bulk                                   : received frames, transmit events,
 *                                                    status and time sync records
 *
 * Every bulk transfer is a batch of 4-byte aligned records and ends with a short
 * packet (or a zero length packet), so nothing depends on wMaxPacketSize
 * (64 full speed, 512 high speed, 1024 SuperSpeed).
 *
 * Command payloads (bit timing, open, status, status codes) are the ones of
 * U2C v1 in u2c_proto.h. All fields are little-endian and byte packed.
 */
#ifndef U2C2_PROTO_H
#define U2C2_PROTO_H

#include "u2c_proto.h"

#define U2C2_PROTO_VERSION_MAJOR 2U
#define U2C2_PROTO_VERSION_MINOR 1U /* 2.1: BUS_ERROR records */
#define U2C2_PROTO_VERSION       ((U2C2_PROTO_VERSION_MAJOR << 8) | U2C2_PROTO_VERSION_MINOR)

/* ------------------------------------------------------------------------ */
/* USB identity                                                             */
/* ------------------------------------------------------------------------ */
/* pid.codes open source VID with its test PID, fine for development only;
   production hardware needs an allocated VID/PID. */
#define U2C2_USB_VID             0x1209U
#define U2C2_USB_PID             0x0001U
#define U2C2_USB_BCD_DEVICE      0x0200U
#define U2C2_IF_CLASS            0xFFU /* vendor specific */
#define U2C2_IF_SUBCLASS         0x55U
#define U2C2_IF_PROTOCOL         0x02U
#define U2C2_EP_OUT              0x01U
#define U2C2_EP_IN               0x81U
#define U2C2_MS_VENDOR_CODE      0x20U /* bRequest of the MS OS 2.0 descriptor request */
/* WinUSB DeviceInterfaceGUID published through the MS OS 2.0 descriptors */
#define U2C2_INTERFACE_GUID      "{6E1B7C2A-3F4D-4C8B-9A1E-2D5F7B9C0A13}"

/* ------------------------------------------------------------------------ */
/* Control requests: bmRequestType 0xC1 (IN) / 0x41 (OUT),                  */
/* wIndex = interface number, wValue = channel                              */
/*                                                                          */
/* OUT requests are commands. They are accepted immediately (a malformed or */
/* overlapping one is stalled) and executed by a device task; the host     */
/* polls GET_RESULT until `sequence` matches and `busy` is 0. IN requests   */
/* are answered directly.                                                   */
/* ------------------------------------------------------------------------ */
#define U2C2_REQ_GET_INFO        0x01U /* IN  u2c2_info_t                        */
#define U2C2_REQ_SET_BITTIMING   0x02U /* OUT u2c_bittiming_req_t                */
#define U2C2_REQ_GET_BITTIMING   0x03U /* IN  u2c_bittiming_result_t             */
#define U2C2_REQ_OPEN            0x04U /* OUT u2c_open_req_t                     */
#define U2C2_REQ_CLOSE           0x05U /* OUT no data                            */
#define U2C2_REQ_GET_STATUS      0x06U /* IN  u2c_status_t                       */
#define U2C2_REQ_GET_RESULT      0x07U /* IN  u2c2_result_t                      */
#define U2C2_REQ_SET_STREAM      0x08U /* OUT u2c2_stream_t                      */
#define U2C2_REQ_GET_TIME        0x09U /* IN  uint64_t microseconds              */
#define U2C2_REQ_ENTER_BOOTLOADER 0x7EU /* reserved                              */

/* Firmware update (OTA). The image is written to the download slot while the
   application keeps running; the bootloader installs it after REBOOT and rolls
   back if the new firmware does not confirm itself. */
#define U2C2_REQ_OTA_INFO        0x30U /* IN  u2c2_ota_info_t                    */
#define U2C2_REQ_OTA_BEGIN       0x31U /* OUT u2c2_ota_begin_t, erases the slot  */
#define U2C2_REQ_OTA_WRITE       0x32U /* OUT u2c2_ota_write_t + data            */
#define U2C2_REQ_OTA_FINISH      0x33U /* OUT verify the image, mark it pending  */
#define U2C2_REQ_OTA_CONFIRM     0x34U /* OUT keep the running (trial) image     */
#define U2C2_REQ_REBOOT          0x35U /* OUT reset shortly after the result     */

/* Other buses (reserved, not implemented by any firmware yet). A device that
   supports them reports U2C_FEAT_RS485 / U2C_FEAT_ETHERCAT. */
#define U2C2_REQ_SET_BUS_CONFIG  0x40U /* OUT u2c2_bus_hdr_t + bus specific data */
#define U2C2_REQ_GET_BUS_CONFIG  0x41U /* IN  same layout                        */
#define U2C2_BUS_RS485           0x01U
#define U2C2_BUS_ETHERCAT        0x02U

/* ------------------------------------------------------------------------ */
/* Bulk records                                                             */
/* ------------------------------------------------------------------------ */
#define U2C2_REC_FRAME           0x01U /* both directions                       */
#define U2C2_REC_TX_EVENT        0x02U /* device -> host                        */
#define U2C2_REC_STATUS          0x03U /* device -> host                        */
#define U2C2_REC_TIME_SYNC       0x04U /* device -> host                        */
#define U2C2_REC_BUS_ERROR       0x05U /* device -> host, U2C_FEAT_BUS_ERRORS   */
#define U2C2_REC_PAD             0x7FU /* ignore                                */

#define U2C2_REC_ALIGN           4U
#define U2C2_ALIGN(n)            (((n) + (U2C2_REC_ALIGN - 1U)) & ~(U2C2_REC_ALIGN - 1U))

#if defined(_MSC_VER)
#pragma pack(push, 1)
#endif

typedef struct U2C_PACKED
{
  uint8_t  type;
  uint8_t  channel;
  uint16_t length;         /* whole record including this header, multiple of 4 */
} u2c2_rec_t;

/* Followed by u2c_dlc_to_len(dlc) data bytes (none for RTR), zero padded to 4 */
typedef struct U2C_PACKED
{
  u2c2_rec_t hdr;
  uint32_t   id;
  uint8_t    flags;        /* U2C_FRAME_*                                     */
  uint8_t    dlc;
  uint16_t   handle;       /* host tag, returned in the transmit event         */
  uint32_t   timestamp_us; /* low 32 bits of the device time, 0 host -> device */
} u2c2_frame_rec_t;

typedef struct U2C_PACKED
{
  u2c2_rec_t hdr;
  uint16_t   handle;
  uint8_t    status;       /* U2C_TX_*                                        */
  uint8_t    reserved;
  uint32_t   timestamp_us;
  uint16_t   credits;      /* free transmit slots of the channel after this event */
  uint16_t   reserved2;
} u2c2_tx_event_rec_t;

typedef struct U2C_PACKED
{
  u2c2_rec_t   hdr;
  u2c_status_t status;
} u2c2_status_rec_t;

typedef struct U2C_PACKED
{
  u2c2_rec_t hdr;
  uint32_t   reserved;
  uint64_t   time_us;      /* full 64-bit device time, extends the 32-bit stamps */
} u2c2_time_sync_rec_t;

/* Error frames seen on the bus (protocol errors detected by the controller).
   Errors that follow each other closely are merged into one record: count > 1,
   code / flags describe the merged errors, timestamp_us is the first one. */
#define U2C2_BUSERR_TX           0x01U /* the adapter was transmitting (TEC rose, or ack / bit error) */
#define U2C2_BUSERR_RX           0x02U /* the adapter was receiving (REC rose)                         */
#define U2C2_BUSERR_DATA_PHASE   0x04U /* error in the data phase of a CAN FD frame with BRS           */
#define U2C2_BUSERR_MIXED        0x08U /* the merged errors had different codes; code is the last one  */
#define U2C2_BUSERR_LOST         0x10U /* the controller's error counter overflowed: count is a minimum */

typedef struct U2C_PACKED
{
  u2c2_rec_t hdr;
  uint8_t    code;         /* U2C_ERR_*                                       */
  uint8_t    flags;        /* U2C2_BUSERR_*                                   */
  uint8_t    state;        /* U2C_BUS_* after the last merged error           */
  uint8_t    tec;
  uint8_t    rec;
  uint8_t    reserved;
  uint16_t   count;        /* errors in this record, >= 1                     */
  uint32_t   timestamp_us; /* first merged error                              */
  uint32_t   total;        /* errors since the channel was opened             */
} u2c2_bus_error_rec_t;

typedef struct U2C_PACKED
{
  uint16_t proto_version;       /* U2C2_PROTO_VERSION                       */
  uint16_t fw_version;
  uint16_t hw_version;
  uint8_t  channel_count;
  uint8_t  reserved;
  uint32_t features;            /* U2C_FEAT_*                               */
  uint32_t can_clock_hz;
  uint32_t max_nominal_bitrate;
  uint32_t max_data_bitrate;
  uint16_t tx_credits;          /* transmit slots per channel               */
  uint16_t reserved2;
  uint32_t max_in_transfer;     /* largest bulk IN transfer the device makes */
  uint32_t max_out_transfer;    /* largest bulk OUT transfer it accepts      */
  uint32_t timestamp_hz;        /* 1000000                                  */
  char     serial[16];
  char     name[24];
} u2c2_info_t;

typedef struct U2C_PACKED
{
  uint32_t in_transfer_size;    /* 0 = device maximum                       */
  uint16_t in_latency_us;       /* how long a partly filled IN batch may wait */
  uint16_t status_period_ms;    /* 0 = default 1000                         */
} u2c2_stream_t;

typedef struct U2C_PACKED
{
  uint8_t  sequence;            /* counts accepted OUT commands, wraps      */
  uint8_t  request;             /* last command                             */
  uint8_t  status;              /* U2C_ST_* of the last command             */
  uint8_t  busy;                /* 1 while the last command is executing    */
} u2c2_result_t;

typedef struct U2C_PACKED
{
  uint8_t  bus;                 /* U2C2_BUS_*                               */
  uint8_t  channel;
  uint16_t length;              /* bytes of bus specific data that follow   */
} u2c2_bus_hdr_t;

/* RS485 physical layer; framing (raw / Modbus RTU / custom) is handled by the host */
typedef struct U2C_PACKED
{
  uint32_t baud;
  uint8_t  data_bits;           /* 7, 8                                     */
  uint8_t  parity;              /* 0 none, 1 odd, 2 even                    */
  uint8_t  stop_bits;           /* 1, 2                                     */
  uint8_t  flags;               /* bit0: 120 ohm termination                */
  uint16_t de_lead_us;          /* driver enable before the first bit       */
  uint16_t de_lag_us;           /* driver enable kept after the last bit    */
  uint16_t rx_idle_us;          /* frame split on line idle                 */
  uint16_t reserved;
} u2c2_rs485_phy_t;

/* OTA states (u2c2_ota_info_t.state) */
#define U2C2_OTA_IDLE            0x01U /* running image confirmed                */
#define U2C2_OTA_PENDING         0x02U /* new image in the slot, installed at reboot */
#define U2C2_OTA_TRIAL           0x04U /* running a new image, not yet confirmed */

/* Result of the last update (u2c2_ota_info_t.result) */
#define U2C2_OTA_RES_NONE        0U
#define U2C2_OTA_RES_INSTALLED   1U
#define U2C2_OTA_RES_ROLLED_BACK 2U
#define U2C2_OTA_RES_BAD_IMAGE   3U

typedef struct U2C_PACKED
{
  uint8_t  state;               /* U2C2_OTA_*                               */
  uint8_t  result;              /* U2C2_OTA_RES_*                           */
  uint8_t  attempts;            /* trial boots of the running image         */
  uint8_t  reserved;
  uint32_t bootloader_version;
  uint32_t slot_size;           /* largest image                            */
  uint32_t write_unit;          /* offset/length granularity of OTA_WRITE   */
  uint32_t max_chunk;           /* data bytes per OTA_WRITE                 */
  uint32_t running_version;     /* image in the execution slot              */
  uint32_t running_size;
  uint32_t running_crc32;
  uint32_t stored_version;      /* image in the download slot (previous or pending) */
  uint32_t stored_size;
  uint32_t stored_crc32;
} u2c2_ota_info_t;

typedef struct U2C_PACKED
{
  uint32_t size;
  uint32_t crc32;               /* CRC-32 (IEEE, as zlib) of the whole image */
  uint32_t version;
} u2c2_ota_begin_t;

typedef struct U2C_PACKED
{
  uint32_t offset;              /* multiple of write_unit                    */
  /* followed by the data, a multiple of write_unit, at most max_chunk bytes */
} u2c2_ota_write_t;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif

static inline uint32_t u2c2_frame_rec_size(uint8_t flags, uint8_t dlc)
{
  const uint32_t data = ((flags & U2C_FRAME_RTR) != 0U) ? 0U : u2c_dlc_to_len(dlc);
  return U2C2_ALIGN((uint32_t)sizeof(u2c2_frame_rec_t) + data);
}

#endif /* U2C2_PROTO_H */
