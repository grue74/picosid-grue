/*
 * picosid-grue: OSC3 right after voice 3's test bit is released, for SID-model detection.
 *
 * Core 0 runs up to ~30 us behind the bus, so its OSC3 is stale a few cycles after a write.
 * Detection routines (e.g. the 1541 Ultimate player's: $D412 = $48, $D40F = $48,
 * $D412 = $24, OSC3 read 4 cycles later: 1 on a 6581, 0 on an 8580) all start voice 3
 * from the test bit. From there OSC3 depends only on the registers and the cycles since the
 * release, so it can be given without core 0: the firmware follows the bus for a while
 * after a release and serves these values (picosid.cpp, fakeRun).
 *
 * fake3_osc3(f, n): OSC3 n cycles after the releasing write (read in the n-th cycle after
 * the write's; n >= 2, as a 6502 fetches an opcode first: lda abs reads at n = 4), as
 * residfp gives it: the accumulator from 0, freq a cycle; the
 * waveform tables and pulldowns of the voice code (pvoice.h); the 8580's tri/saw output
 * one cycle late. Not covered (fake3_start says no): noise, and voice 3 synced or ring
 * modulated (voice 2's state is core 0's). host/fakecheck compares it with the voice code.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_FAKE3_H
#define PICOSID_FAKE3_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct fake3
{
    uint8_t reg[0x15];              /* the shadow of $D400-$D414 */
    uint32_t freq, pw;
    const int16_t *wave;            /* [4096] */
    const int16_t *pulldown;        /* NULL: none */
    uint32_t noPulse;
    uint32_t firstTriSaw;           /* 8580: the pipeline's value in the first cycle */
    uint8_t waveform, is6581, triSaw8580;
} fake3;

/* the pulldown table for a waveform (pvoice.c's choice) */
static inline const int16_t *fake3_pulldown(const int16_t *t, uint8_t waveform)
{
    if (t == 0)
        return 0;               /* no tables (during a profile build) */
    switch (waveform & 7)
    {
    case 3: return t + 0 * 4096;
    case 4: return (waveform & 0x8) ? t + 4 * 4096 : 0;
    case 5: return t + 1 * 4096;
    case 6: return t + 2 * 4096;
    case 7: return t + 3 * 4096;
    default: return 0;
    }
}

/* a write to voice 3's registers; returns 1 when it releases the test bit in a way
 * fake3_osc3 covers (then the run starts), else 0 */
static inline int fake3_write(fake3 *f, int reg, uint8_t value, int is6581,
                              const int16_t *waveTables, const int16_t *pulldownTables)
{
    if (reg < 0 || reg > 0x14)
        return 0;
    const uint8_t old = f->reg[reg];
    f->reg[reg] = value;
    if (reg != 0x12 || !(old & 0x08) || (value & 0x08))
        return 0;
    /* released: noise, sync and ring need more than the registers */
    if ((value & 0x80) || (value & 0x02) || ((value & 0x04) && (value & 0x10)))
        return 0;
    f->waveform = (uint8_t)(value >> 4);
    if (f->waveform == 0)
        return 0;                   /* the floating DAC: leave it to core 0 */
    f->freq = f->reg[0x0e] | (uint32_t)f->reg[0x0f] << 8;
    f->pw = (f->reg[0x10] | (uint32_t)f->reg[0x11] << 8) & 0xfff;
    f->wave = waveTables + (f->waveform & 3) * 4096;
    f->pulldown = fake3_pulldown(pulldownTables, f->waveform);
    f->noPulse = (f->waveform & 4) ? 0 : 0xfff;
    f->is6581 = (uint8_t)is6581;
    f->triSaw8580 = (uint8_t)(!is6581 && (f->waveform & 3));
    /* the pipeline held the test-bit waveform's table value at 0 (if it had a waveform) */
    f->firstTriSaw = (old >> 4) ? (uint32_t)waveTables[((old >> 4) & 3) * 4096] : 0;
    return 1;
}

/* OSC3 in the n-th cycle after the release (n >= 1) */
static inline uint8_t fake3_osc3(const fake3 *f, uint32_t n)
{
    /* the pulse is the previous cycle's comparison (it ran during the test bit too) */
    const uint32_t prev = (f->freq * (n - 1)) & 0xffffff;
    const uint32_t pulse = ((prev >> 12) >= f->pw) ? 0xfff : 0;
    /* the 8580's tri/saw part is the previous cycle's table value */
    uint32_t tri;
    if (!f->triSaw8580)
        tri = (uint32_t)f->wave[((f->freq * n) & 0xffffff) >> 12];
    else if (n == 1)
        tri = f->firstTriSaw;
    else
        tri = (uint32_t)f->wave[prev >> 12];
    uint32_t out = tri & (f->noPulse | pulse);
    if (f->pulldown)
        out = (uint32_t)f->pulldown[out];
    return (uint8_t)(out >> 4);
}

#ifdef __cplusplus
}
#endif

#endif
