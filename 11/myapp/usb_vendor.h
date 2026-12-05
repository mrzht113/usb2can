#ifndef _USB_VENDOR_H
#define _USB_VENDOR_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Vendor specific USB interface for U2C v2: one bulk OUT and one bulk IN endpoint,
 * EP0 vendor requests to the interface, BOS + MS OS 2.0 descriptors so Windows binds
 * WinUSB automatically. Replaces the CubeMX generated CDC ACM device (app_usbx_init)
 * when the U2C v2 mode is selected.
 *
 * A high-speed or SuperSpeed revision only needs new descriptors (packet sizes) and
 * a different device controller driver; the functions below stay the same.
 */

typedef struct
{
  /* IN request (device -> host), called in interrupt context: fill buf, return the
     length, or -1 to stall */
  int32_t (*request_in)(uint8_t request, uint16_t value, uint8_t *buf, uint32_t max_len);
  /* OUT request (host -> device) with its data stage, called in interrupt context:
     return false to stall */
  bool (*request_out)(uint8_t request, uint16_t value, const uint8_t *data, uint32_t len);
} usb_vendor_callbacks_t;

/* Initialises USBX with the vendor device; call instead of app_usbx_init() */
uint32_t usb_vendor_init(const usb_vendor_callbacks_t *callbacks);

bool     usb_vendor_configured(void);

/* Largest bulk transfer in each direction (USBX endpoint buffer) */
uint32_t usb_vendor_max_transfer(void);

/* Blocks for the next bulk OUT transfer; *data points into the endpoint buffer and is
   valid until the next call */
bool     usb_vendor_read(const uint8_t **data, uint32_t *len);

/* Zero-copy bulk IN: fill usb_vendor_in_buffer(), then send len bytes. The transfer
   ends with a short packet or a zero length packet. NULL when not configured. */
uint8_t *usb_vendor_in_buffer(void);
bool     usb_vendor_write(uint32_t len);

void     usb_vendor_serial(char serial[16]);

#endif
