#ifndef _USB_LINK_H
#define _USB_LINK_H

#include <stdbool.h>
#include <stdint.h>
#include "ux_api.h"
#include "ux_device_class_cdc_acm.h"

/*
 * Byte stream link between the host and the protocol layers (SLCAN, U2C).
 * Today it is a USB CDC ACM interface on the full-speed USB peripheral.
 * A later hardware revision (high-speed USB, vendor class bulk endpoints)
 * only needs a new implementation of these functions.
 */

void usb_link_init(void);

/* Called from the CDC ACM activate/deactivate callbacks, NULL on detach */
void slcan_cdc_attach(UX_SLAVE_CLASS_CDC_ACM *cdc_acm);

bool usb_link_connected(void);

/* Blocks until data arrives; returns false when the link is down */
bool usb_link_read(uint8_t *buf, uint32_t size, uint32_t *actual);

/* Thread safe, writes the whole buffer as one unit */
void usb_link_write(const void *buf, uint32_t len);

#endif
