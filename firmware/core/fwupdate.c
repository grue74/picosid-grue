/*
 * picosid-grue: the firmware update's worker (core/fwupdate.h): checks a frame, inflates the
 * image and writes it to the flash, a 4 KB sector at a time, each read back and compared.
 * At the end the whole image is read back and its CRC-32 compared with the header's.
 *
 * Core 1 runs it on the board (from flash: it's in libfwupdate.a, which the linker script
 * keeps there; the flash operations themselves are the firmware's, from RAM).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <string.h>
#include "fwupdate.h"

uint16_t fw_crc16(uint16_t crc, const uint8_t *p, size_t n)
{
    // CRC-16/CCITT-FALSE (poly 0x1021, start 0xffff): Python's binascii.crc_hqx(data, 0xffff)
    while (n--)
    {
        crc ^= (uint16_t)(*p++ << 8);
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

uint32_t fw_crc32(uint32_t crc, const uint8_t *p, size_t n)
{
    // zlib's CRC-32 (reflected 0xedb88320), bit by bit: no table in flash or RAM
    crc = ~crc;
    while (n--)
    {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

void fw_update_init(fw_update *u, const fw_flash *flash, uint32_t base, uint32_t limit)
{
    memset(u, 0, sizeof *u);
    u->flash = *flash;
    u->base = base;
    u->limit = limit;
}

/* a fatal error: every frame gets it until a new header */
static int fail(fw_update *u, int status)
{
    u->failed = (uint8_t)status;
    return status;
}

/* the window's sector at u->written into the flash, then read back */
static int write_sector(fw_update *u, const uint8_t *data)
{
    const uint32_t offset = u->base + u->written;
    if (offset < u->base || offset + FW_SECTOR > u->limit)
        return FW_ST_FLASH;         // can't happen (the header's length was checked)
    if (u->flash.erase(u->flash.user, offset) || u->flash.program(u->flash.user, offset, data))
        return FW_ST_FLASH;
    u->flash.read(u->flash.user, offset, u->check, FW_SECTOR);
    if (memcmp(u->check, data, FW_SECTOR) != 0)
        return FW_ST_FLASH;
    u->written += FW_SECTOR;
    return FW_ST_OK;
}

/* the whole sectors inflated and not written yet */
static int flush_sectors(fw_update *u)
{
    while (u->out - u->written >= FW_SECTOR)
    {
        // the window is a multiple of the sector, so a sector never wraps in it
        const int st = write_sector(u, u->window + (u->written & (TINFL_LZ_DICT_SIZE - 1)));
        if (st != FW_ST_OK)
            return st;
    }
    return FW_ST_OK;
}

/* inflate some packed bytes (more: more may come); FW_ST_OK, FW_ST_DONE (the stream ended)
   or an error */
static int inflate(fw_update *u, const uint8_t *in, size_t n, int more)
{
    const mz_uint32 flags = more ? TINFL_FLAG_HAS_MORE_INPUT : 0;
    for (;;)
    {
        const size_t at = u->out & (TINFL_LZ_DICT_SIZE - 1);
        size_t inBytes = n, outBytes = TINFL_LZ_DICT_SIZE - at;
        const tinfl_status s = tinfl_decompress(&u->inflater, in, &inBytes, u->window,
                                                u->window + at, &outBytes, flags);
        in += inBytes;
        n -= inBytes;
        u->out += (uint32_t)outBytes;
        if (u->out > u->header.rawLength)
            return FW_ST_INFLATE;   // more than the header said
        const int st = flush_sectors(u);
        if (st != FW_ST_OK)
            return st;
        if (s == TINFL_STATUS_DONE)
            return n ? FW_ST_INFLATE : FW_ST_DONE;      // nothing may follow the stream
        if (s < 0)
            return FW_ST_INFLATE;
        if (s == TINFL_STATUS_NEEDS_MORE_INPUT && n == 0)
            return more ? FW_ST_OK : FW_ST_INFLATE;     // the stream ended too soon
        // TINFL_STATUS_HAS_MORE_OUTPUT (the window's end): on
    }
}

static int take_header(fw_update *u, const uint8_t *d, uint32_t n)
{
    const fw_flash flash = u->flash;
    const uint32_t base = u->base, limit = u->limit;
    fw_update_init(u, &flash, base, limit);     // a header always starts over
    if (n != FW_HEADER_SIZE)
        return FW_ST_HEADER;
    fw_header h;
    h.magic = le32(d);
    h.format = d[4];
    h.reserved = 0;
    h.frames = (uint16_t)(d[6] | d[7] << 8);
    h.rawLength = le32(d + 8);
    h.rawCrc = le32(d + 12);
    memcpy(h.version, d + 16, sizeof h.version);
    h.version[sizeof h.version - 1] = 0;
    if (h.magic != FW_MAGIC || h.format != FW_FORMAT || h.rawLength == 0 ||
        h.rawLength > limit - base)
        return FW_ST_HEADER;
    u->header = h;
    tinfl_init(&u->inflater);
    u->started = 1;
    return FW_ST_OK;
}

static int take_end(fw_update *u)
{
    int st = FW_ST_DONE;
    // the stream must be complete: else a last call without more input says why not
    if (!u->streamDone)
        st = inflate(u, NULL, 0, 0);
    if (st == FW_ST_DONE && u->out != u->header.rawLength)
        st = FW_ST_VERIFY;
    // the last part sector, filled up as erased flash
    if (st == FW_ST_DONE && u->out > u->written)
    {
        uint8_t *sector = u->window + (u->written & (TINFL_LZ_DICT_SIZE - 1));
        memset(sector + (u->out - u->written), 0xff, FW_SECTOR - (u->out - u->written));
        if (write_sector(u, sector) != FW_ST_OK)
            st = FW_ST_FLASH;
    }
    // the whole image read back
    if (st == FW_ST_DONE)
    {
        uint32_t crc = 0;
        for (uint32_t at = 0; at < u->header.rawLength; at += FW_SECTOR)
        {
            const uint32_t n = u->header.rawLength - at < FW_SECTOR ? u->header.rawLength - at
                                                                    : FW_SECTOR;
            u->flash.read(u->flash.user, u->base + at, u->check, n);
            crc = fw_crc32(crc, u->check, n);
        }
        if (crc != u->header.rawCrc)
            st = FW_ST_VERIFY;
    }
    u->ended = 1;
    u->endStatus = (uint8_t)st;
    if (st != FW_ST_DONE)
        fail(u, st);
    return st;
}

int fw_frame_check(uint8_t kind, const uint8_t *frame, uint32_t length)
{
    if (length < FW_FRAME_HEAD + 2)
        return 0;
    const uint32_t n = frame[2] | (uint32_t)frame[3] << 8;
    if (FW_FRAME_HEAD + n + 2 != length)
        return 0;
    const uint16_t want = (uint16_t)(frame[length - 2] | frame[length - 1] << 8);
    uint16_t crc = fw_crc16(0xffff, &kind, 1);
    crc = fw_crc16(crc, frame, FW_FRAME_HEAD + n);
    return crc == want;
}

int fw_update_frame(fw_update *u, uint8_t kind, const uint8_t *frame, uint32_t length)
{
    if (!fw_frame_check(kind, frame, length))
        return FW_ST_CRC;
    const uint32_t number = frame[0] | (uint32_t)frame[1] << 8;
    const uint32_t n = frame[2] | (uint32_t)frame[3] << 8;
    const uint8_t *data = frame + FW_FRAME_HEAD;

    if (kind == FW_KIND_HEADER)
        return take_header(u, data, n);
    if (kind != FW_KIND_DATA && kind != FW_KIND_END)
        return FW_ST_KIND;
    if (!u->started)
        return FW_ST_NO_HEADER;
    if (u->ended)
        return kind == FW_KIND_END && number == u->next ? u->endStatus : FW_ST_ORDER;
    if (u->failed)
        return u->failed;
    // the frame before again (its answer was lost): taken already
    if (u->next && number == (uint32_t)u->next - 1 && kind == FW_KIND_DATA)
        return FW_ST_OK;
    if (number != u->next)
        return FW_ST_ORDER;
    if (kind == FW_KIND_END)
        return n ? FW_ST_CRC : take_end(u);
    if (n == 0)
        return FW_ST_CRC;
    int st = inflate(u, data, n, 1);
    if (st == FW_ST_DONE)
    {
        u->streamDone = 1;
        st = FW_ST_OK;              // the stream's end: the end frame finishes it
    }
    if (st != FW_ST_OK)
        return fail(u, st);
    u->next++;
    return FW_ST_OK;
}
