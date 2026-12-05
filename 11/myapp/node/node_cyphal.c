/*
 * Cyphal node on libcanard v5 (third_party/libcanard), memory from o1heap.
 * Messages are serialized by hand (the DSDL types used here are small and fixed).
 */
#include "node.h"

#if NODE_PROTOCOL == NODE_PROTO_CYPHAL

#include <string.h>
#include "can_core.h"
#include "canard.h"
#include "fw_version.h"
#include "o1heap.h"

#define SUBJECT_HEARTBEAT 7509U     /* uavcan.node.Heartbeat.1.0 */
#define SUBJECT_VALUES    1000U     /* u32 counter + 4 x float32 */
#define SUBJECT_LED       1001U     /* u8 command */
#define SERVICE_GET_INFO  430U      /* uavcan.node.GetInfo.1.0 */

#define PEER_TIMEOUT_MS   3000U     /* heartbeat is 1 Hz; 3 missed -> offline */
#define MAX_PENDING_INFO  4U

static uint8_t heap_arena[8U * 1024U] __attribute__((aligned(O1HEAP_ALIGNMENT)));
static O1HeapInstance *heap;
static canard_t canard;

static canard_subscription_t sub_heartbeat;
static canard_subscription_t sub_led;
static canard_subscription_t sub_get_info;

static uint8_t tid_heartbeat;
static uint8_t tid_values;
static uint64_t next_heartbeat_us;
static uint64_t next_values_us;
static uint32_t peer_seen_ms[CANARD_NODE_ID_CAPACITY];   /* 0 = never seen */

/* GetInfo requests arrive in a callback that must not call back into the library: answer from poll */
static struct
{
  uint8_t client;
  uint8_t transfer_id;
} pending_info[MAX_PENDING_INFO];
static uint8_t pending_info_count;

/******************************************************************************/
/* Platform glue                                                              */
/******************************************************************************/
static void *mem_alloc(canard_mem_t mem, size_t size)
{
  (void)mem;
  return o1heapAllocate(heap, size);
}

static void mem_free(canard_mem_t mem, size_t size, void *ptr)
{
  (void)mem;
  (void)size;
  o1heapFree(heap, ptr);
}

static const canard_mem_vtable_t mem_vtable = {.free = mem_free, .alloc = mem_alloc};

static canard_us_t cb_now(const canard_t *self)
{
  (void)self;
  return (canard_us_t)can_core_now_us64();
}

static bool cb_tx(canard_t *self, void *user_context, canard_us_t deadline, uint_least8_t iface_index, bool fd,
                  uint32_t extended_can_id, canard_bytes_t can_data)
{
  can_core_frame_t f;

  (void)self;
  (void)user_context;
  (void)deadline;
  (void)iface_index;
  if (can_data.size > 64U)
  {
    return true;   /* cannot happen; drop instead of retrying forever */
  }
  f.hdr.id = extended_can_id;
  f.hdr.flags = (uint8_t)(U2C_FRAME_EXT | (fd ? (U2C_FRAME_FD | U2C_FRAME_BRS) : 0U));
  f.hdr.dlc = canard_len_to_dlc[can_data.size];
  f.hdr.channel = 0U;
  f.hdr.handle = 0U;
  f.hdr.timestamp_us = 0U;
  memcpy(f.data, can_data.data, can_data.size);
  return can_core_node_send(&f);   /* false: queue full, libcanard retries on the next poll */
}

static const canard_vtable_t canard_vtable = {.now = cb_now, .tx = cb_tx, .filter = NULL};

static void free_payload(canard_payload_t payload)
{
  if (payload.origin.data != NULL)
  {
    mem_free((canard_mem_t){0}, payload.origin.size, payload.origin.data);
  }
}

/******************************************************************************/
/* Subscriptions                                                              */
/******************************************************************************/
static void on_heartbeat(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                         uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
  (void)self;
  (void)priority;
  (void)transfer_id;
  if (source_node_id < CANARD_NODE_ID_CAPACITY)
  {
    peer_seen_ms[source_node_id] = (uint32_t)((uint64_t)timestamp / 1000U) | 1U;
  }
  free_payload(payload);
}

static void on_led(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                   uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
  (void)self;
  (void)timestamp;
  (void)priority;
  (void)source_node_id;
  (void)transfer_id;
  if (payload.view.size >= 1U)
  {
    node_led(((const uint8_t *)payload.view.data)[0]);
  }
  free_payload(payload);
}

static void on_get_info(canard_subscription_t *self, canard_us_t timestamp, canard_prio_t priority,
                        uint_least8_t source_node_id, uint_least8_t transfer_id, canard_payload_t payload)
{
  (void)self;
  (void)timestamp;
  (void)priority;
  if (pending_info_count < MAX_PENDING_INFO)
  {
    pending_info[pending_info_count].client = source_node_id;
    pending_info[pending_info_count].transfer_id = transfer_id;
    pending_info_count++;
  }
  free_payload(payload);
}

static const canard_subscription_vtable_t vt_heartbeat = {.on_message = on_heartbeat};
static const canard_subscription_vtable_t vt_led = {.on_message = on_led};
static const canard_subscription_vtable_t vt_get_info = {.on_message = on_get_info};

/******************************************************************************/
/* Messages                                                                   */
/******************************************************************************/
static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

static canard_bytes_chain_t chain(const void *data, size_t size)
{
  canard_bytes_chain_t c = {.bytes = {.size = size, .data = data}, .next = NULL};
  return c;
}

static uint8_t peers_online(uint64_t now)
{
  const uint32_t now_ms = (uint32_t)(now / 1000U);
  uint8_t n = 0U;

  for (uint32_t i = 0U; i < CANARD_NODE_ID_CAPACITY; i++)
  {
    if ((i != canard.node_id) && (peer_seen_ms[i] != 0U) && ((uint32_t)(now_ms - peer_seen_ms[i]) < PEER_TIMEOUT_MS))
    {
      n++;
    }
  }
  return n;
}

/* uavcan.node.Heartbeat.1.0: uint32 uptime, Health (uint2), Mode (uint3), uint8 vendor status */
static void publish_heartbeat(uint64_t now)
{
  uint8_t buf[7];

  put_u32(buf, node_uptime_s());
  buf[4] = 0U;   /* health NOMINAL */
  buf[5] = 0U;   /* mode OPERATIONAL */
  buf[6] = peers_online(now);
  (void)canard_publish_13b(&canard, (canard_us_t)(now + 1000000U), 1U, canard_prio_nominal, SUBJECT_HEARTBEAT,
                           tid_heartbeat++, chain(buf, sizeof(buf)), NULL);
}

/* Same layout as can_view's "Cyphal publish": u32 counter + 4 x float32, little endian */
static void publish_values(uint64_t now)
{
  uint8_t buf[20];

  put_u32(buf, node_counter());
  for (int i = 0; i < 4; i++)
  {
    const float v = node_value(i);
    memcpy(&buf[4 + 4 * i], &v, 4);
  }
  (void)canard_publish_13b(&canard, (canard_us_t)(now + 100000U), 1U, canard_prio_nominal, SUBJECT_VALUES,
                           tid_values++, chain(buf, sizeof(buf)), NULL);
}

/* uavcan.node.GetInfo.1.0 response */
static void respond_get_info(uint64_t now, uint8_t client, uint8_t transfer_id)
{
  static const char name[] = "org.claude.usb2can.node";
  uint8_t buf[2 + 2 + 2 + 8 + 16 + 1 + sizeof(name) + 1 + 1];
  const volatile uint32_t *uid_reg = (const volatile uint32_t *)UID_BASE;
  /* The UID area only allows 32-bit reads: a byte-wise memcpy straight from it faults */
  const uint32_t uid[3] = {uid_reg[0], uid_reg[1], uid_reg[2]};
  size_t n = 0U;

  buf[n++] = 1U;                                       /* protocol_version 1.0 */
  buf[n++] = 0U;
  buf[n++] = (uint8_t)(APP_HW_VERSION >> 8);           /* hardware_version */
  buf[n++] = (uint8_t)APP_HW_VERSION;
  buf[n++] = (uint8_t)(APP_FW_VERSION >> 8);           /* software_version */
  buf[n++] = (uint8_t)APP_FW_VERSION;
  memset(&buf[n], 0, 8);                               /* software_vcs_revision_id */
  n += 8U;
  memset(&buf[n], 0, 16);                              /* unique_id: 96-bit MCU UID */
  memcpy(&buf[n], uid, 12);
  n += 16U;
  buf[n++] = (uint8_t)(sizeof(name) - 1U);             /* name */
  memcpy(&buf[n], name, sizeof(name) - 1U);
  n += sizeof(name) - 1U;
  buf[n++] = 0U;                                       /* software_image_crc: none */
  buf[n++] = 0U;                                       /* certificate_of_authenticity: none */
  (void)canard_respond(&canard, (canard_us_t)(now + 1000000U), canard_prio_nominal, SERVICE_GET_INFO, client,
                       transfer_id, chain(buf, n), NULL);
}

/******************************************************************************/
/* Node interface                                                             */
/******************************************************************************/
void node_proto_init(void)
{
  const canard_mem_t mem = {.vtable = &mem_vtable, .context = NULL};
  const canard_mem_set_t mem_set = {mem, mem, mem, mem, mem};
  const volatile uint32_t *uid = (const volatile uint32_t *)UID_BASE;   /* 32-bit reads only */
  const uint64_t seed = ((uint64_t)(uid[0] ^ uid[2]) << 32) | uid[1];

  heap = o1heapInit(heap_arena, sizeof(heap_arena));
  (void)canard_new(&canard, &canard_vtable, mem_set, 1U, 32U, seed, 0U);
  (void)canard_set_node_id(&canard, (uint_least8_t)NODE_ID);
  canard.tx.fd = can_core_node_fd();

  (void)canard_subscribe_13b(&canard, &sub_heartbeat, SUBJECT_HEARTBEAT, 7U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                             &vt_heartbeat);
  (void)canard_subscribe_13b(&canard, &sub_led, SUBJECT_LED, 1U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us, &vt_led);
  (void)canard_subscribe_request(&canard, &sub_get_info, SERVICE_GET_INFO, 0U, CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_us,
                                 &vt_get_info);
}

void node_proto_rx(const void *frame)
{
  const can_core_frame_t *f = (const can_core_frame_t *)frame;
  canard_bytes_t data;

  /* Cyphal uses extended data frames only */
  if (((f->hdr.flags & U2C_FRAME_EXT) == 0U) || ((f->hdr.flags & U2C_FRAME_RTR) != 0U))
  {
    return;
  }
  data.size = canard_dlc_to_len[f->hdr.dlc & 0x0FU];
  data.data = f->data;
  (void)canard_ingest_frame(&canard, (canard_us_t)can_core_now_us64(), 0U, f->hdr.id, data);
}

void node_proto_poll(uint64_t now)
{
  /* Follow the bus configuration: the host may have opened it in Classic CAN or CAN FD */
  canard.tx.fd = can_core_node_fd();

  if (now >= next_heartbeat_us)
  {
    next_heartbeat_us = now + 1000000U;
    publish_heartbeat(now);
  }
  if (now >= next_values_us)
  {
    next_values_us = now + 100000U;
    publish_values(now);
  }
  while (pending_info_count > 0U)
  {
    pending_info_count--;
    respond_get_info(now, pending_info[pending_info_count].client, pending_info[pending_info_count].transfer_id);
  }
  canard_poll(&canard, can_core_node_can_send() ? 1U : 0U);
}

#endif
