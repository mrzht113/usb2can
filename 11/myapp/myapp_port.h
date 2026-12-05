#ifndef _MYAPP_PORT_H
#define _MYAPP_PORT_H

#include "stm32_hal.h"
#include "mx_usb_drd_fs.h"
#include "mx_gpio_default.h"
#include "mx_usbx_device.h"

void led_blink_2();
void hardware_init();
void app_init();
#endif
