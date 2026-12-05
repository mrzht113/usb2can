#include "ota_app.h"
#include "fw_version.h"
#include "ota_flash.h"
#include "ota_layout.h"
#include "ota_meta.h"
#include <string.h>
#include "stm32c5xx.h"
#include "stm32c5xx_ll_iwdg.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

#define OTA_CONFIRM_AFTER_MS  3000U /* healthy run time before a trial image confirms itself */

typedef struct
{
  uint32_t magic;
  uint32_t version;
} bl_info_t;

#define OTA_BL_MAGIC 0x42433255U /* "U2CB", see bootloader/bl_main.c */

static SemaphoreHandle_t ota_lock;
static ota_rec_t ota_rec;           /* current log state */
static bool ota_loading;            /* between BEGIN and FINISH */
static u2c2_ota_begin_t ota_new;    /* image being downloaded */
static uint32_t ota_bl_version;

static bool ota_commit(void)
{
  return ota_meta_write(&ota_rec);
}

void ota_app_init(void)
{
  ota_lock = xSemaphoreCreateMutex();
  if (!ota_meta_read(&ota_rec))
  {
    ota_meta_default(&ota_rec); /* no bootloader state yet: flashed through SWD */
  }

#if FW_RELEASE
  /* The bootloader version lives right after its vector table */
  for (uint32_t addr = OTA_BL_ADDR; addr < OTA_BL_ADDR + 0x400U; addr += 4U)
  {
    const bl_info_t *bl = (const bl_info_t *)addr;
    if (bl->magic == OTA_BL_MAGIC)
    {
      ota_bl_version = bl->version;
      break;
    }
  }
#else
  /* Debug build runs at 0x08000000 without a bootloader: OTA stays disabled
     (ota_bl_version == 0 makes OTA_BEGIN answer U2C_ST_UNSUPPORTED) */
  ota_bl_version = 0U;
#endif
}

void ota_app_poll(bool host_connected)
{
  static uint32_t healthy_ms;

#if defined(OTA_TEST_BROKEN_IMAGE)
  /* Test build only: acts like firmware that hangs before it can confirm itself,
     so the bootloader has to roll it back */
  (void)host_connected;
  return;
#endif

  /* Harmless when the watchdog is not running (normal boots) */
  LL_IWDG_ReloadCounter(IWDG);

  if (ota_rec.state != OTA_ST_TRIAL)
  {
    return;
  }
  healthy_ms = host_connected ? (healthy_ms + 100U) : 0U;
  if (healthy_ms >= OTA_CONFIRM_AFTER_MS)
  {
    (void)ota_app_confirm();
  }
}

void ota_app_info(u2c2_ota_info_t *info)
{
  memset(info, 0, sizeof(*info));
  info->state = (ota_rec.state == OTA_ST_PENDING) ? U2C2_OTA_PENDING
              : (ota_rec.state == OTA_ST_TRIAL) ? U2C2_OTA_TRIAL : U2C2_OTA_IDLE;
  info->result = ota_rec.result;
  info->attempts = ota_rec.attempts;
  info->bootloader_version = ota_bl_version;
  info->slot_size = OTA_SLOT_SIZE;
  info->write_unit = OTA_PROGRAM_UNIT;
  info->max_chunk = OTA_APP_MAX_CHUNK;
  info->running_version = ota_rec.a.version;
  info->running_size = ota_rec.a.size;
  info->running_crc32 = ota_rec.a.crc32;
  info->stored_version = ota_rec.b.version;
  info->stored_size = ota_rec.b.size;
  info->stored_crc32 = ota_rec.b.crc32;
}

uint8_t ota_app_begin(const u2c2_ota_begin_t *req)
{
  uint8_t status = U2C_ST_OK;

  if ((ota_bl_version == 0U) || (req->size < 8U) || (req->size > OTA_SLOT_SIZE))
  {
    return (ota_bl_version == 0U) ? U2C_ST_UNSUPPORTED : U2C_ST_INVALID_PARAM;
  }

  xSemaphoreTake(ota_lock, portMAX_DELAY);
  if (ota_rec.state == OTA_ST_TRIAL)
  {
    /* Slot B still holds the previous image needed for a rollback */
    status = U2C_ST_BAD_STATE;
  }
  else
  {
    if (ota_rec.state == OTA_ST_PENDING)
    {
      /* Drop the pending image before its slot is overwritten */
      ota_rec.state = OTA_ST_IDLE;
      memset(&ota_rec.b, 0, sizeof(ota_rec.b));
      if (!ota_commit())
      {
        status = U2C_ST_HW_ERROR;
      }
    }
    for (uint32_t addr = OTA_SLOT_B_ADDR; (status == U2C_ST_OK) && (addr < OTA_SLOT_B_ADDR + req->size); addr += OTA_PAGE_SIZE)
    {
      if (!ota_flash_is_erased(addr, OTA_PAGE_SIZE) && !ota_flash_erase_page(addr))
      {
        status = U2C_ST_HW_ERROR;
      }
    }
    ota_new = *req;
    ota_loading = status == U2C_ST_OK;
  }
  xSemaphoreGive(ota_lock);
  return status;
}

uint8_t ota_app_write(uint32_t offset, const uint8_t *data, uint32_t len)
{
  if (!ota_loading)
  {
    return U2C_ST_BAD_STATE;
  }
  if (((offset % OTA_PROGRAM_UNIT) != 0U) || ((len % OTA_PROGRAM_UNIT) != 0U) || (len == 0U)
      || (len > OTA_APP_MAX_CHUNK) || (offset + len > ((ota_new.size + OTA_PROGRAM_UNIT - 1U) & ~(OTA_PROGRAM_UNIT - 1U))))
  {
    return U2C_ST_INVALID_PARAM;
  }
  return ota_flash_program(OTA_SLOT_B_ADDR + offset, data, len) ? U2C_ST_OK : U2C_ST_HW_ERROR;
}

uint8_t ota_app_finish(void)
{
  const uint32_t sp = *(const uint32_t *)OTA_SLOT_B_ADDR;
  const uint32_t pc = *(const uint32_t *)(OTA_SLOT_B_ADDR + 4U);
  uint8_t status = U2C_ST_OK;

  if (!ota_loading)
  {
    return U2C_ST_BAD_STATE;
  }
  ota_loading = false;

  /* Whole image as received, and a vector table for code linked at slot A */
  if ((ota_crc32(0U, (const void *)OTA_SLOT_B_ADDR, ota_new.size) != ota_new.crc32)
      || (sp < 0x20000000U) || (sp > 0x20010000U) || ((pc & 1U) == 0U)
      || (pc < OTA_SLOT_A_ADDR) || (pc >= OTA_SLOT_A_ADDR + OTA_SLOT_SIZE))
  {
    return U2C_ST_INVALID_PARAM;
  }

  xSemaphoreTake(ota_lock, portMAX_DELAY);
  ota_rec.state = OTA_ST_PENDING;
  ota_rec.b.size = ota_new.size;
  ota_rec.b.crc32 = ota_new.crc32;
  ota_rec.b.version = ota_new.version;
  if (!ota_commit())
  {
    status = U2C_ST_HW_ERROR;
  }
  xSemaphoreGive(ota_lock);
  return status;
}

uint8_t ota_app_confirm(void)
{
  uint8_t status = U2C_ST_OK;

  xSemaphoreTake(ota_lock, portMAX_DELAY);
  if (ota_rec.state == OTA_ST_TRIAL)
  {
    ota_rec.state = OTA_ST_IDLE;
    ota_rec.result = OTA_RES_INSTALLED;
    ota_rec.attempts = 0U;
    if (!ota_commit())
    {
      status = U2C_ST_HW_ERROR;
    }
  }
  xSemaphoreGive(ota_lock);
  return status;
}
