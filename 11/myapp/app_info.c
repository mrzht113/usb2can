#include "fw_version.h"
#include "ota_layout.h"

/* Right after the vector table (see the linker script): lets the host read the
   version of an image file before sending it. */
__attribute__((section(".app_info"), used)) const ota_app_info_t app_info =
{
  OTA_APP_MAGIC,
  APP_FW_VERSION,
  APP_NAME,
  __DATE__ " " __TIME__
};
