/*
 * picosid-grue: the saved settings' flash log. See settingslog.h.
 *
 * A record: "PSet" (4), a version (1), the settings (12: profile, sample level, POT modes
 * X/Y, calibration X min/max, Y min/max little-endian), a CRC-16 (2) over those 17 bytes;
 * the rest of the page stays erased (0xff).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include "settingslog.h"

#include <string.h>

#define SL_VERSION 1
#define SL_BODY 17
#define SL_RECORD (SL_BODY + 2)

static uint16_t crc16(const uint8_t *p, int n)
{
    uint16_t c = 0xffff;                /* CRC-16/CCITT-FALSE */
    while (n--)
    {
        c ^= (uint16_t)(*p++ << 8);
        for (int k = 0; k < 8; k++)
            c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

static void encode(const sc_settings *s, uint8_t r[SL_RECORD])
{
    r[0] = 'P'; r[1] = 'S'; r[2] = 'e'; r[3] = 't';
    r[4] = SL_VERSION;
    r[5] = s->profile;
    r[6] = s->sampleLevel;
    r[7] = s->potMode[0];
    r[8] = s->potMode[1];
    for (int a = 0; a < 2; a++)
        for (int m = 0; m < 2; m++)
        {
            r[9 + a * 4 + m * 2] = (uint8_t)s->cal[a][m];
            r[10 + a * 4 + m * 2] = (uint8_t)(s->cal[a][m] >> 8);
        }
    const uint16_t c = crc16(r, SL_BODY);
    r[SL_BODY] = (uint8_t)c;
    r[SL_BODY + 1] = (uint8_t)(c >> 8);
}

static int decode(const uint8_t *r, sc_settings *s)
{
    if (r[0] != 'P' || r[1] != 'S' || r[2] != 'e' || r[3] != 't' || r[4] != SL_VERSION)
        return 0;
    if (crc16(r, SL_BODY) != (uint16_t)(r[SL_BODY] | r[SL_BODY + 1] << 8))
        return 0;
    if (r[7] >= SC_POT_MODES || r[8] >= SC_POT_MODES)
        return 0;
    s->profile = r[5];
    s->sampleLevel = r[6];
    s->potMode[0] = r[7];
    s->potMode[1] = r[8];
    for (int a = 0; a < 2; a++)
        for (int m = 0; m < 2; m++)
            s->cal[a][m] = (uint16_t)(r[9 + a * 4 + m * 2] | r[10 + a * 4 + m * 2] << 8);
    return 1;
}

static int erased(const uint8_t *p)
{
    for (int i = 0; i < SL_PAGE; i++)
        if (p[i] != 0xff)
            return 0;
    return 1;
}

/* the first erased page after the last used one (pages fill in order), or -1 */
static int freePage(const sl_flash *f)
{
    int k = SL_PAGES;
    while (k > 0 && erased(f->sector + (k - 1) * SL_PAGE))
        k--;
    return k < SL_PAGES ? k : -1;
}

int sl_load(const sl_flash *f, sc_settings *s)
{
    for (int k = SL_PAGES - 1; k >= 0; k--)
        if (decode(f->sector + k * SL_PAGE, s))
            return 1;
    return 0;
}

int sl_save(const sl_flash *f, const sc_settings *s)
{
    uint8_t page[SL_PAGE];
    memset(page, 0xff, sizeof page);
    encode(s, page);
    int k = freePage(f);
    int r = 1;
    if (k < 0)
    {
        f->erase(f->ctx);
        k = 0;
        r = 2;
    }
    f->program(f->ctx, (uint32_t)(k * SL_PAGE), page);
    return r;
}

int sl_maintain(const sl_flash *f, const sc_settings *s)
{
    if (freePage(f) >= 0)
        return 0;
    f->erase(f->ctx);
    sl_save(f, s);
    return 1;
}
