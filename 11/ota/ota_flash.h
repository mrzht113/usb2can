#ifndef OTA_FLASH_H
#define OTA_FLASH_H

#include <stdbool.h>
#include <stdint.h>

/* Minimal flash driver (LL based, no HAL state), used by the bootloader and the application. */

bool     ota_flash_erase_page(uint32_t addr);
/* addr and len multiple of OTA_PROGRAM_UNIT; the target must be erased */
bool     ota_flash_program(uint32_t addr, const void *data, uint32_t len);
bool     ota_flash_copy_page(uint32_t dst, uint32_t src); /* erase dst, then copy one page */
bool     ota_flash_is_erased(uint32_t addr, uint32_t len);

uint32_t ota_crc32(uint32_t crc, const void *data, uint32_t len); /* start with 0 */

#endif
