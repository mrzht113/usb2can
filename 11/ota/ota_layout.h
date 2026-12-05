#ifndef OTA_LAYOUT_H
#define OTA_LAYOUT_H

#include <stdint.h>

/*
 * Flash layout for STM32C542RC (256 KB, 2 banks x 16 pages of 8 KB).
 * Shared by the bootloader and the application.
 *
 *   bank 1  0x08000000  pages 0-1    bootloader              16 KB
 *           0x08004000  pages 2-14   slot A (executes here) 104 KB
 *           0x0801E000  page 15      reserved (app data)      8 KB
 *   bank 2  0x08020000  pages 0-12   slot B (download)      104 KB
 *           0x0803A000  page 13      swap scratch             8 KB
 *           0x0803C000  pages 14-15  boot state log, 2 pages 16 KB
 *
 * The application runs from bank 1 and writes slot B in bank 2, so flash
 * programming does not stall the CPU (read-while-write between banks).
 */

#define OTA_PAGE_SIZE          0x2000U
#define OTA_BANK_SIZE          0x20000U
#define OTA_FLASH_BASE         0x08000000U

#define OTA_BL_ADDR            0x08000000U
#define OTA_BL_SIZE            0x4000U
#define OTA_SLOT_A_ADDR        0x08004000U
#define OTA_SLOT_B_ADDR        0x08020000U
#define OTA_SLOT_PAGES         13U
#define OTA_SLOT_SIZE          (OTA_SLOT_PAGES * OTA_PAGE_SIZE) /* 104 KB: largest image */
#define OTA_SCRATCH_ADDR       0x0803A000U
#define OTA_META0_ADDR         0x0803C000U
#define OTA_META1_ADDR         0x0803E000U

#define OTA_PROGRAM_UNIT       16U   /* quad-word, ECC protected: written once per erase */
#define OTA_MAX_BOOT_ATTEMPTS  3U    /* unconfirmed boots of a new image before rollback */
#define OTA_TRIAL_WDG_MS       8000U /* watchdog armed by the bootloader for a trial boot */

/* Boot state machine, stored in the log */
#define OTA_ST_IDLE            0x01U /* slot A confirmed, nothing pending                  */
#define OTA_ST_PENDING         0x02U /* slot B holds a verified image to install           */
#define OTA_ST_SWAPPING        0x03U /* installing: A <-> B page swap in progress          */
#define OTA_ST_TRIAL           0x04U /* new image in A, not yet confirmed, B holds old one */
#define OTA_ST_REVERTING       0x05U /* rolling back: A <-> B swap in progress             */

/* Result of the last update, reported to the host */
#define OTA_RES_NONE           0U
#define OTA_RES_INSTALLED      1U /* new image confirmed                               */
#define OTA_RES_ROLLED_BACK    2U /* new image never confirmed, previous one restored  */
#define OTA_RES_BAD_IMAGE      3U /* slot B failed verification, nothing installed     */

typedef struct
{
  uint32_t size;
  uint32_t crc32;
  uint32_t version;
} ota_image_t;

/* One log entry, 3 quad-words. The newest valid entry is the current state. */
typedef struct
{
  uint32_t    magic;       /* OTA_REC_MAGIC                              */
  uint32_t    seq;         /* increases with every entry                 */
  uint8_t     state;       /* OTA_ST_*                                   */
  uint8_t     result;      /* OTA_RES_* of the last update               */
  uint8_t     attempts;    /* trial boots so far                         */
  uint8_t     swap_page;   /* swap progress: next page ...               */
  uint8_t     swap_step;   /* ... and next step (0 A->scratch, 1 B->A, 2 scratch->B) */
  uint8_t     reserved[3];
  ota_image_t a;           /* image currently in slot A                  */
  ota_image_t b;           /* image currently in slot B                  */
  uint32_t    spare;       /* keeps the entry a multiple of 16 bytes     */
  uint32_t    crc;         /* CRC-32 of all fields above                 */
} ota_rec_t;

#define OTA_REC_SIZE           48U

#define OTA_REC_MAGIC          0x3141544FU /* "OTA1" */

/* Placed by the application right after its vector table (section .app_info),
   so tools can read the version from an image file. */
typedef struct
{
  uint32_t magic;          /* OTA_APP_MAGIC */
  uint32_t version;        /* major << 8 | minor */
  char     name[24];
  char     build[24];      /* __DATE__ " " __TIME__ */
} ota_app_info_t;

#define OTA_APP_MAGIC          0x41433255U /* "U2CA" */

#endif
