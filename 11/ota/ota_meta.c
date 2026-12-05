#include "ota_meta.h"
#include "ota_flash.h"
#include <stddef.h>
#include <string.h>

#define SLOTS_PER_PAGE (OTA_PAGE_SIZE / OTA_REC_SIZE)

_Static_assert(sizeof(ota_rec_t) == OTA_REC_SIZE, "log entry must be 3 quad-words");

static const uint32_t meta_pages[2] = {OTA_META0_ADDR, OTA_META1_ADDR};

static bool rec_valid(const ota_rec_t *r)
{
  return (r->magic == OTA_REC_MAGIC) && (r->crc == ota_crc32(0U, r, offsetof(ota_rec_t, crc)));
}

/* Newest entry and where the next one goes */
static bool meta_scan(ota_rec_t *newest, uint32_t *page_idx, uint32_t *next_slot)
{
  bool found = false;
  uint32_t best_page = 0U;

  for (uint32_t p = 0U; p < 2U; p++)
  {
    for (uint32_t s = 0U; s < SLOTS_PER_PAGE; s++)
    {
      const ota_rec_t *r = (const ota_rec_t *)(meta_pages[p] + (s * OTA_REC_SIZE));
      if (rec_valid(r) && (!found || ((int32_t)(r->seq - newest->seq) > 0)))
      {
        *newest = *r;
        best_page = p;
        found = true;
      }
    }
  }

  /* Next free slot after the last used one in the page holding the newest entry;
     a partly written (invalid) entry is skipped, never rewritten */
  *page_idx = best_page;
  *next_slot = SLOTS_PER_PAGE;
  for (uint32_t s = SLOTS_PER_PAGE; s > 0U; s--)
  {
    if (!ota_flash_is_erased(meta_pages[best_page] + ((s - 1U) * OTA_REC_SIZE), OTA_REC_SIZE))
    {
      *next_slot = s;
      break;
    }
    if (s == 1U)
    {
      *next_slot = 0U;
    }
  }
  return found;
}

void ota_meta_default(ota_rec_t *rec)
{
  memset(rec, 0, sizeof(*rec));
  rec->state = OTA_ST_IDLE;
  rec->result = OTA_RES_NONE;
}

bool ota_meta_read(ota_rec_t *rec)
{
  uint32_t page;
  uint32_t slot;

  return meta_scan(rec, &page, &slot);
}

bool ota_meta_write(ota_rec_t *rec)
{
  ota_rec_t last;
  uint32_t page;
  uint32_t slot;
  uint32_t addr;
  const bool found = meta_scan(&last, &page, &slot);

  rec->magic = OTA_REC_MAGIC;
  rec->seq = found ? (last.seq + 1U) : 1U;
  rec->spare = 0U;
  rec->crc = ota_crc32(0U, rec, offsetof(ota_rec_t, crc));

  if (found && (slot < SLOTS_PER_PAGE))
  {
    addr = meta_pages[page] + (slot * OTA_REC_SIZE);
  }
  else
  {
    /* Page full (or empty log): start the other page. The full page keeps the
       previous state until the new entry is complete. */
    page = found ? (page ^ 1U) : 0U;
    addr = meta_pages[page];
    if (!ota_flash_is_erased(addr, OTA_PAGE_SIZE) && !ota_flash_erase_page(addr))
    {
      return false;
    }
  }
  return ota_flash_program(addr, rec, OTA_REC_SIZE);
}
