/*
 * picosid-grue: the saved settings, a log in one flash sector. Each save programs the next
 * erased 256-byte page with a record (no erase: flash programming only clears bits); at
 * power-on the last valid record wins. 16 saves per sector; the sector is erased when a
 * save finds it full (and at power-on, so that rarely happens during play). A record cut
 * short by a power loss fails its check and is skipped; its page isn't reused.
 *
 * The flash itself is behind callbacks (the board: the SDK's flash_range_*; the host test:
 * an array).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_SETTINGSLOG_H
#define PICOSID_SETTINGSLOG_H

#include <stdint.h>

#include "sidconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SL_SECTOR 4096
#define SL_PAGE 256
#define SL_PAGES (SL_SECTOR / SL_PAGE)

typedef struct sl_flash
{
    const uint8_t *sector;          /* the sector, readable (memory-mapped) */
    void (*program)(void *ctx, uint32_t offset, const uint8_t page[SL_PAGE]);
    void (*erase)(void *ctx);
    void *ctx;
} sl_flash;

/* the last valid record into s: 1, or 0 (none: s untouched) */
int sl_load(const sl_flash *f, sc_settings *s);

/* saves s: 1 = programmed a page, 2 = erased the sector first (it was full) */
int sl_save(const sl_flash *f, const sc_settings *s);

/* at power-on: if no page is free, erase and save s again (so saves during play don't
 * erase); returns 1 if it did */
int sl_maintain(const sl_flash *f, const sc_settings *s);

#ifdef __cplusplus
}
#endif

#endif
