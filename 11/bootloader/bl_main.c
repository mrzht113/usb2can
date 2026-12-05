/*
 * usb2can bootloader
 *
 * Installs an image downloaded by the application into slot B, with rollback:
 *
 *   PENDING   verify slot B -> swap A <-> B page by page -> TRIAL
 *   TRIAL     count the boot, arm the watchdog, start the new image; after
 *             OTA_MAX_BOOT_ATTEMPTS boots without confirmation -> REVERTING
 *   REVERTING swap back -> IDLE (previous image restored)
 *   IDLE      start slot A
 *
 * Every swap step is logged before the next one starts. A step always erases
 * its destination and copies from a source that is still intact, so after a
 * power loss the interrupted step is simply done again.
 *
 * No USB, no RTOS, no HAL state: LL headers and CMSIS only.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "stm32c5xx.h"
#include "stm32c5xx_ll_iwdg.h"
#include "ota_flash.h"
#include "ota_layout.h"
#include "ota_meta.h"

#define BL_VERSION 0x0100U

typedef struct
{
  uint32_t magic;   /* OTA_BL_MAGIC */
  uint32_t version;
} bl_info_t;

#define OTA_BL_MAGIC 0x42433255U /* "U2CB" */

/* Found by the application with a scan of the first kilobyte of the bootloader */
__attribute__((section(".bl_info"), used)) const bl_info_t bl_info = {OTA_BL_MAGIC, BL_VERSION};

static uint32_t page_a(uint32_t i) { return OTA_SLOT_A_ADDR + (i * OTA_PAGE_SIZE); }
static uint32_t page_b(uint32_t i) { return OTA_SLOT_B_ADDR + (i * OTA_PAGE_SIZE); }

static void fatal(void)
{
  /* Nothing bootable: stay here, the board can be reflashed through SWD */
  for (;;)
  {
    __WFI();
  }
}

static bool image_ok(uint32_t slot, const ota_image_t *img)
{
  return (img->size >= 8U) && (img->size <= OTA_SLOT_SIZE)
         && (ota_crc32(0U, (const void *)slot, img->size) == img->crc32);
}

/* A plausible vector table for code linked at slot A */
static bool vectors_ok(uint32_t slot)
{
  const uint32_t sp = *(const uint32_t *)slot;
  const uint32_t pc = *(const uint32_t *)(slot + 4U);
  const uint32_t pc_base = OTA_SLOT_A_ADDR;

  return (sp >= 0x20000000U) && (sp <= 0x20010000U) && ((pc & 1U) != 0U)
         && (pc >= pc_base) && (pc < pc_base + OTA_SLOT_SIZE);
}

/* Swap slots A and B through the scratch page, resuming from rec->swap_page/step */
static bool swap_slots(ota_rec_t *rec)
{
  while (rec->swap_page < OTA_SLOT_PAGES)
  {
    const uint32_t i = rec->swap_page;
    bool ok;

    switch (rec->swap_step)
    {
      case 0U:  ok = ota_flash_copy_page(OTA_SCRATCH_ADDR, page_a(i)); break; /* A -> scratch */
      case 1U:  ok = ota_flash_copy_page(page_a(i), page_b(i)); break;       /* B -> A       */
      default:  ok = ota_flash_copy_page(page_b(i), OTA_SCRATCH_ADDR); break; /* scratch -> B */
    }
    if (!ok)
    {
      return false;
    }

    if (rec->swap_step >= 2U)
    {
      rec->swap_step = 0U;
      rec->swap_page++;
    }
    else
    {
      rec->swap_step++;
    }
    if (!ota_meta_write(rec))
    {
      return false;
    }
  }
  return true;
}

static void swap_image_info(ota_rec_t *rec)
{
  const ota_image_t t = rec->a;
  rec->a = rec->b;
  rec->b = t;
  rec->swap_page = 0U;
  rec->swap_step = 0U;
}

static void watchdog_start(uint32_t ms)
{
  /* LSI 32 kHz / 256 = 125 Hz */
  uint32_t reload = (ms * 125U) / 1000U;

  if (reload > 0xFFFU)
  {
    reload = 0xFFFU;
  }
  LL_IWDG_Enable(IWDG);
  LL_IWDG_EnableWriteAccess(IWDG);
  LL_IWDG_SetPrescaler(IWDG, LL_IWDG_PRESCALER_256);
  LL_IWDG_SetReloadCounter(IWDG, reload);
  while (LL_IWDG_IsReady(IWDG) == 0U)
  {
  }
  LL_IWDG_ReloadCounter(IWDG);
}

static void start_app(void)
{
  const uint32_t sp = *(const uint32_t *)OTA_SLOT_A_ADDR;
  const uint32_t pc = *(const uint32_t *)(OTA_SLOT_A_ADDR + 4U);

  __disable_irq();
  SysTick->CTRL = 0U;
  for (uint32_t i = 0U; i < (sizeof(NVIC->ICER) / sizeof(NVIC->ICER[0])); i++)
  {
    NVIC->ICER[i] = 0xFFFFFFFFU;
    NVIC->ICPR[i] = 0xFFFFFFFFU;
  }
  SCB->VTOR = OTA_SLOT_A_ADDR;
  __DSB();
  __ISB();
  __set_MSP(sp);
  __enable_irq(); /* reset state: the application expects interrupts enabled */
  ((void (*)(void))pc)();
  fatal();
}

int main(void)
{
  ota_rec_t rec;

  if (!ota_meta_read(&rec))
  {
    ota_meta_default(&rec); /* fresh device: slot A was flashed through SWD */
  }

  for (;;)
  {
    switch (rec.state)
    {
      case OTA_ST_PENDING:
        if (!image_ok(OTA_SLOT_B_ADDR, &rec.b) || !vectors_ok(OTA_SLOT_B_ADDR))
        {
          rec.state = OTA_ST_IDLE;
          rec.result = OTA_RES_BAD_IMAGE;
          memset(&rec.b, 0, sizeof(rec.b));
          (void)ota_meta_write(&rec);
          break;
        }
        rec.state = OTA_ST_SWAPPING;
        rec.swap_page = 0U;
        rec.swap_step = 0U;
        if (!ota_meta_write(&rec))
        {
          fatal();
        }
        break;

      case OTA_ST_SWAPPING:
        if (!swap_slots(&rec))
        {
          fatal();
        }
        swap_image_info(&rec);
        rec.state = OTA_ST_TRIAL;
        rec.attempts = 0U;
        (void)ota_meta_write(&rec);
        break;

      case OTA_ST_TRIAL:
        if ((rec.attempts >= OTA_MAX_BOOT_ATTEMPTS) || !image_ok(OTA_SLOT_A_ADDR, &rec.a))
        {
          rec.state = OTA_ST_REVERTING;
          rec.swap_page = 0U;
          rec.swap_step = 0U;
          if (!ota_meta_write(&rec))
          {
            fatal();
          }
          break;
        }
        rec.attempts++;
        (void)ota_meta_write(&rec);
        watchdog_start(OTA_TRIAL_WDG_MS);
        start_app();
        break;

      case OTA_ST_REVERTING:
        if (!swap_slots(&rec))
        {
          fatal();
        }
        swap_image_info(&rec);
        rec.state = OTA_ST_IDLE;
        rec.result = OTA_RES_ROLLED_BACK;
        rec.attempts = 0U;
        (void)ota_meta_write(&rec);
        break;

      default: /* OTA_ST_IDLE */
        if (!vectors_ok(OTA_SLOT_A_ADDR))
        {
          fatal();
        }
        start_app();
        break;
    }
  }
}
