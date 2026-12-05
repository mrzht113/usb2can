#ifndef _SLCAN_H
#define _SLCAN_H

#include "stm32_hal.h"
#include "usb_link.h"

/* SLCAN (Lawicel + CANable 2.0 FD extensions) bridge between USB CDC ACM and FDCAN1 */
void slcan_init(hal_fdcan_handle_t *hfdcan);

/* slcan_cdc_attach() (called by the generated CDC ACM code) lives in usb_link.c */

#endif
