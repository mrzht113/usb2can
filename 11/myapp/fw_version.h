#ifndef _FW_VERSION_H
#define _FW_VERSION_H

/* major << 8 | minor; can be overridden from CMake: -DAPP_FW_VERSION=0x0202 */
#ifndef APP_FW_VERSION
#define APP_FW_VERSION 0x0201U
#endif

/* 0: debug, linked at 0x08000000, no bootloader, no OTA
   1: release, linked at 0x08004000 behind the bootloader, OTA enabled
   Set by CMake (-DFW_RELEASE=ON), see CMakeLists.txt */
#ifndef FW_RELEASE
#define FW_RELEASE 0
#endif

#define APP_HW_VERSION 0x0001U
#define APP_NAME       "STM32C5 U2C"

#endif
