#ifndef _OTA_APP_H
#define _OTA_APP_H

#include <stdbool.h>
#include <stdint.h>
#include "u2c2_proto.h"

/* Application side of the firmware update: download into slot B, hand over to the
   bootloader, confirm a trial image. See ota/ota_layout.h for the flash layout. */

void    ota_app_init(void);

/* Call every ~100 ms: feeds the watchdog armed by the bootloader for a trial boot and
   confirms the trial image once it has run for a while with the host connected */
void    ota_app_poll(bool host_connected);

void    ota_app_info(u2c2_ota_info_t *info);

/* Commands, task context; return U2C_ST_* */
uint8_t ota_app_begin(const u2c2_ota_begin_t *req);
uint8_t ota_app_write(uint32_t offset, const uint8_t *data, uint32_t len);
uint8_t ota_app_finish(void);
uint8_t ota_app_confirm(void);

#define OTA_APP_MAX_CHUNK 240U /* data bytes per OTA_WRITE: fits the 256-byte EP0 buffer */

#endif
