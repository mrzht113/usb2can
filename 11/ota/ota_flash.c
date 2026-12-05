#include "ota_flash.h"
#include "ota_layout.h"
#include "stm32c5xx.h"
#include "stm32c5xx_ll_flash.h"

static bool flash_wait(void)
{
  uint32_t errors;

  while (LL_FLASH_IsActiveFlag(FLASH, LL_FLASH_FLAG_STATUS_ALL) != 0U)
  {
  }
  errors = LL_FLASH_ReadFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
  if (errors != 0U)
  {
    LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
    return false;
  }
  LL_FLASH_ClearFlag_EOP(FLASH);
  return true;
}

static void flash_unlock(void)
{
  if (LL_FLASH_IsLocked(FLASH) != 0U)
  {
    LL_FLASH_SetUnlockKey(FLASH, LL_FLASH_KEY1);
    LL_FLASH_SetUnlockKey(FLASH, LL_FLASH_KEY2);
  }
  LL_FLASH_ClearFlag(FLASH, LL_FLASH_FLAG_ERRORS_ALL);
}

static void flash_lock(void)
{
  LL_FLASH_Lock(FLASH);
}

bool ota_flash_erase_page(uint32_t addr)
{
  const uint32_t offset = addr - OTA_FLASH_BASE;
  const uint32_t bank = (offset < OTA_BANK_SIZE) ? LL_FLASH_ERASE_BANK_1 : LL_FLASH_ERASE_BANK_2;
  const uint32_t page = (offset % OTA_BANK_SIZE) / OTA_PAGE_SIZE;
  bool ok;

  if ((addr < OTA_SLOT_A_ADDR) || ((offset % OTA_PAGE_SIZE) != 0U)) /* never the bootloader */
  {
    return false;
  }

  flash_unlock();
  ok = flash_wait();
  if (ok)
  {
    LL_FLASH_StartErasePage(FLASH, bank, LL_FLASH_ERASE_USER_AREA, page);
    ok = flash_wait();
    LL_FLASH_DisablePageErase(FLASH);
  }
  flash_lock();
  return ok;
}

bool ota_flash_program(uint32_t addr, const void *data, uint32_t len)
{
  const uint8_t *src = (const uint8_t *)data;
  bool ok = true;

  if ((addr < OTA_SLOT_A_ADDR) || ((addr % OTA_PROGRAM_UNIT) != 0U) || ((len % OTA_PROGRAM_UNIT) != 0U))
  {
    return false;
  }

  flash_unlock();
  ok = flash_wait();
  LL_FLASH_EnableProgramming(FLASH);
  for (uint32_t pos = 0U; ok && (pos < len); pos += OTA_PROGRAM_UNIT)
  {
    volatile uint32_t *dst = (volatile uint32_t *)(addr + pos);
    uint32_t words[4];
    uint32_t primask;

    /* The source may be unaligned (USB buffers) */
    for (uint32_t i = 0U; i < 16U; i++)
    {
      ((uint8_t *)words)[i] = src[pos + i];
    }

    primask = __get_PRIMASK();
    __disable_irq();
    dst[0] = words[0];
    dst[1] = words[1];
    dst[2] = words[2];
    dst[3] = words[3];
    __set_PRIMASK(primask);

    ok = flash_wait();
  }
  LL_FLASH_DisableProgramming(FLASH);
  flash_lock();

  /* Read back */
  for (uint32_t pos = 0U; ok && (pos < len); pos++)
  {
    ok = *(volatile const uint8_t *)(addr + pos) == src[pos];
  }
  return ok;
}

bool ota_flash_copy_page(uint32_t dst, uint32_t src)
{
  return ota_flash_erase_page(dst) && ota_flash_program(dst, (const void *)src, OTA_PAGE_SIZE);
}

bool ota_flash_is_erased(uint32_t addr, uint32_t len)
{
  for (uint32_t i = 0U; i < len; i += 4U)
  {
    if (*(volatile const uint32_t *)(addr + i) != 0xFFFFFFFFU)
    {
      return false;
    }
  }
  return true;
}

uint32_t ota_crc32(uint32_t crc, const void *data, uint32_t len)
{
  const uint8_t *p = (const uint8_t *)data;

  crc = ~crc;
  while (len-- > 0U)
  {
    crc ^= *p++;
    for (uint32_t b = 0U; b < 8U; b++)
    {
      crc = ((crc & 1U) != 0U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
    }
  }
  return ~crc;
}
