#ifndef _U2C_H
#define _U2C_H

#include "stm32_hal.h"

/* U2C binary protocol bridge between the USB link and FDCAN1, see protocol/U2C_PROTOCOL.md */
void u2c_init(hal_fdcan_handle_t *hfdcan);

#endif
