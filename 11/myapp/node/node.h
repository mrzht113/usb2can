#ifndef _NODE_H
#define _NODE_H

/*
 * On-board protocol node: the adapter is also a station on the bus.
 * One protocol is compiled in (CMake option NODE_PROTOCOL = none / canopen / cyphal):
 *
 *   CANopen (CANopenNode v4), node-ID NODE_ID (default 0x10)
 *     heartbeat 0x700+ID every 1 s, SDO server 0x600/0x580+ID, EMCY 0x80+ID
 *     TPDO1 0x180+ID every 100 ms: u32 counter, i16 analog1, i16 analog2 (OD 0x2000, 0x2001)
 *     RPDO1 0x200+ID: u8 LED (OD 0x2002) -> board LED PA5
 *     starts OPERATIONAL by itself; NMT commands (0x000) work as usual
 *
 *   Cyphal (libcanard v5), node-ID NODE_ID (default 10)
 *     uavcan.node.Heartbeat.1.0 on subject 7509 every 1 s (vendor status = other nodes seen)
 *     subject 1000 every 100 ms: u32 counter + 4 x float32 sine values (same layout as can_view)
 *     subject 1001 in: u8 LED command 0 off / 1 on / 2 toggle
 *     uavcan.node.GetInfo.1.0 server (service 430)
 *
 * The node runs whether or not the USB host is connected, see can_core.h.
 */

#include <stdbool.h>
#include <stdint.h>

#define NODE_PROTO_NONE    0
#define NODE_PROTO_CANOPEN 1
#define NODE_PROTO_CYPHAL  2

#ifndef NODE_PROTOCOL
#define NODE_PROTOCOL NODE_PROTO_NONE
#endif

/* Bus settings while the host has not opened the channel */
#ifndef NODE_BITRATE
#define NODE_BITRATE      1000000U
#endif
#ifndef NODE_SP
#define NODE_SP           875U
#endif
#ifndef NODE_DATA_BITRATE
#define NODE_DATA_BITRATE 0U       /* 0 = Classic CAN */
#endif
#ifndef NODE_DATA_SP
#define NODE_DATA_SP      750U
#endif

#ifndef NODE_ID
#if NODE_PROTOCOL == NODE_PROTO_CANOPEN
#define NODE_ID 0x10U
#else
#define NODE_ID 10U
#endif
#endif

#if NODE_PROTOCOL != NODE_PROTO_NONE

void node_init(void);

/* ---- Provided by node.c for the protocol implementations ---- */
void     node_led(uint8_t cmd);          /* 0 off, 1 on, 2 toggle */
bool     node_led_state(void);
uint32_t node_uptime_s(void);
/* Demo process values, refreshed every 100 ms */
uint32_t node_counter(void);
float    node_value(int i);              /* i = 0..3, sine, phase shifted by 90 degrees */

/* ---- Implemented by node_canopen.c / node_cyphal.c ---- */
void node_proto_init(void);
void node_proto_rx(const void *frame);   /* const can_core_frame_t * */
void node_proto_poll(uint64_t now_us);

#else
static inline void node_init(void) {}
#endif

#endif
