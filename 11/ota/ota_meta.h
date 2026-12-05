#ifndef OTA_META_H
#define OTA_META_H

#include <stdbool.h>
#include "ota_layout.h"

/*
 * Boot state log: append-only entries in two alternating flash pages.
 * An interrupted write leaves an entry with a bad CRC that is ignored, so the
 * state read back is always the last completely written one.
 */

/* Newest valid entry; false when the log is empty (fresh device) */
bool ota_meta_read(ota_rec_t *rec);

/* Appends rec (magic, seq and crc are filled in) */
bool ota_meta_write(ota_rec_t *rec);

/* State of a device whose log is empty: slot A confirmed, size unknown */
void ota_meta_default(ota_rec_t *rec);

#endif
