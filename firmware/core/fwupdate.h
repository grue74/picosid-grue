/*
 * picosid-grue: the firmware update from the C64 (docs/firmware-update.md).
 *
 * The C64 sends frames over the SID bus. A write to $D41E starts a frame (its value: the
 * kind), the frame's bytes follow on $D41D: the number (2 bytes, low first), the length of
 * the data (2 bytes, 0-4096), the data, and a CRC-16 (CCITT-FALSE, low byte first) of the
 * kind, number, length and data. A frame starts over at every $D41E write, so a lost or an
 * extra byte only costs that frame (its CRC fails, or it never completes and the C64 sends
 * it again).
 *
 *   'H' (number 0)  the header: fw_header, then the update starts (again) from the top
 *   'D' (0, 1, ...) the packed image (raw deflate), in order
 *   'E' (number n)  the end: the board finishes the image and checks it in the flash
 *
 * The board answers each frame on $D41D-$D41F: FW_ANSWER, the frame number's low byte, a
 * status (FW_ST_*, all $A0-$AF: the three bytes can't all be one stale bus value). First
 * FW_ST_BUSY at once, then the result. A frame the board already took (its answer was lost)
 * is answered OK again and not used twice.
 *
 * Two halves: fw_rx collects a frame (core 0, per byte: in RAM), fw_update checks it,
 * inflates it and writes the flash (core 1: may run from flash, between flash operations).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_FWUPDATE_H
#define PICOSID_FWUPDATE_H

#include <stdint.h>
#include <stddef.h>
#include "tinfl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FW_ANSWER 0x55              /* 'U' on $D41D */
#define FW_BLOCK_MAX 4096           /* the data in one frame */
#define FW_FRAME_HEAD 4             /* number, length */
#define FW_FRAME_MAX (FW_FRAME_HEAD + FW_BLOCK_MAX + 2)
#define FW_SECTOR 4096              /* the flash's erase unit */

enum
{
    FW_KIND_HEADER = 'H',
    FW_KIND_DATA = 'D',
    FW_KIND_END = 'E',
    FW_KIND_REBOOT = 'R',           /* after the end: reboot now (the firmware's, no data) */
};

enum
{
    FW_ST_READY = 0xa0,             /* update mode is on: send the header */
    FW_ST_BUSY = 0xa1,              /* the frame came: working on it */
    FW_ST_OK = 0xa2,                /* taken: send the next */
    FW_ST_CRC = 0xa3,               /* the CRC didn't match: send it again */
    FW_ST_ORDER = 0xa4,             /* not the frame expected (nothing changed) */
    FW_ST_HEADER = 0xa5,            /* a bad header: not this board's image, or too big */
    FW_ST_INFLATE = 0xa6,           /* the packed data is broken (fatal: start over) */
    FW_ST_FLASH = 0xa7,             /* the flash didn't take a sector (fatal) */
    FW_ST_VERIFY = 0xa8,            /* the image in the flash isn't the header's (fatal) */
    FW_ST_NO_HEADER = 0xa9,         /* data before a header */
    FW_ST_DONE = 0xaa,              /* the end: the image is in the flash and checked */
    FW_ST_KIND = 0xab,              /* an unknown frame kind */
    /* update mode refused (the answer instead of READY; the board waits for 'R') */
    FW_ST_NO_SLOTS = 0xac,          /* no partition table: no slot to write (USB once) */
    FW_ST_TRIAL = 0xad,             /* this firmware is on trial: confirm it first */
    /* the confirm command ($0F) */
    FW_ST_NOT_TRIAL = 0xae,         /* nothing to confirm: this firmware isn't on trial */
};

/* the header frame's data (little-endian) */
#define FW_MAGIC 0x57465350u        /* "PSFW" */
#define FW_FORMAT 1
#define FW_HEADER_SIZE 32
typedef struct fw_header
{
    uint32_t magic;
    uint8_t format;
    uint8_t reserved;
    uint16_t frames;                /* the data frames (for picoflash's progress) */
    uint32_t rawLength;             /* the image's bytes */
    uint32_t rawCrc;                /* its CRC-32 (zlib's) */
    char version[16];               /* text, zero padded */
} fw_header;

uint16_t fw_crc16(uint16_t crc, const uint8_t *p, size_t n);
uint32_t fw_crc32(uint32_t crc, const uint8_t *p, size_t n);    /* start with 0 */

/* ---- core 0: collecting a frame ---- */

enum { FW_RX_OFF, FW_RX_IDLE, FW_RX_FILLING, FW_RX_FULL };

typedef struct fw_rx
{
    uint8_t *buf;                   /* FW_FRAME_MAX bytes */
    volatile uint8_t state;         /* FW_RX_*: FULL until the worker releases it */
    uint8_t kind;
    uint16_t pos, need;
    uint32_t frames, dropped;       /* counts: completed, given up (too long, or busy) */
} fw_rx;

/* a write to $D41D-$D41F in update mode; returns 1 when it completed a frame (the state is
   FW_RX_FULL then, until fw_rx_release) */
int fw_rx_write(fw_rx *rx, int reg, uint8_t value);
/* the frame is done with: collect the next */
void fw_rx_release(fw_rx *rx);

/* ---- core 1: checking, inflating and writing ---- */

typedef struct fw_flash
{
    void *user;
    /* erase the 4 KB sector at a flash offset; then program it whole; 0 = ok */
    int (*erase)(void *user, uint32_t offset);
    int (*program)(void *user, uint32_t offset, const uint8_t *data);
    /* read back */
    void (*read)(void *user, uint32_t offset, uint8_t *data, uint32_t n);
} fw_flash;

typedef struct fw_update
{
    tinfl_decompressor inflater;
    uint8_t window[TINFL_LZ_DICT_SIZE];     /* the inflater's output, a ring (32 KB) */
    uint8_t check[FW_SECTOR];               /* a sector read back */
    fw_flash flash;
    uint32_t base, limit;           /* the area the image goes to: flash offsets, sectors */
    fw_header header;
    uint32_t out;                   /* bytes inflated */
    uint32_t written;               /* bytes in the flash (whole sectors) */
    uint16_t next;                  /* the data frame expected */
    uint8_t started;                /* a header was taken */
    uint8_t streamDone;             /* the deflate stream's end came */
    uint8_t ended;                  /* the end frame was taken: FW_ST_DONE or the error */
    uint8_t failed;                 /* a fatal status: every frame gets it, until a header */
    uint8_t endStatus;
} fw_update;

/* the area: [base, limit), 4 KB aligned */
void fw_update_init(fw_update *u, const fw_flash *flash, uint32_t base, uint32_t limit);
/* 1 if a frame's length and CRC are right (fw_update_frame checks it itself) */
int fw_frame_check(uint8_t kind, const uint8_t *frame, uint32_t length);
/* a completed frame (kind, its bytes as collected); returns an FW_ST_ */
int fw_update_frame(fw_update *u, uint8_t kind, const uint8_t *frame, uint32_t length);
/* the frame's length as collected (FW_FRAME_HEAD + data + 2) */
static inline uint32_t fw_frame_length(const fw_rx *rx) { return rx->pos; }

#ifdef __cplusplus
}
#endif

#endif
