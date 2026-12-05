#ifndef _U2C2_H
#define _U2C2_H

#include "stm32_hal.h"

/* U2C v2 over the vendor USB interface, see protocol/U2C2_PROTOCOL.md.
   Also initialises USBX (instead of the generated CDC ACM device). */
void u2c2_init(hal_fdcan_handle_t *hfdcan);

#endif
