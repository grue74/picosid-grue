/*
 * picosid-grue: the fixed-point filter's benchmark, shared by the board (firmware/bench,
 * timed) and the host (firmware/host/pfexport, which computes the expected results).
 *
 * A register dump drives the SID core's voices; their outputs are buffered a block at a
 * time, then the filter runs over the block (only that part is timed), with the filter
 * register writes applied at their cycles. Two hashes: of the filter's inputs (the voices,
 * which use floats: if they differ, the output can't be compared) and of its outputs.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_FILTERBENCH_H
#define PICOSID_FILTERBENCH_H

#include <cstddef>
#include <cstdint>

#include "sidcore.h"
#include "testscript.h"

extern "C" {
#include "pfilter6581.h"
}

namespace picosid
{

struct FilterBenchResult
{
    uint64_t sidCycles = 0;
    uint64_t cpuCycles = 0;     ///< in the filter only
    uint32_t worstBlock = 0;    ///< CPU cycles of the slowest block
    uint64_t steps = 0;         ///< filter steps (every rateDiv SID cycles)
    uint64_t stepCycles = 0;    ///< CPU cycles in the steps alone
    uint64_t voiceCycles = 0;   ///< CPU cycles in the voices (and the register writes)
    uint32_t inputHash = 2166136261u;
    uint32_t outputHash = 2166136261u;
    uint32_t stepHash = 2166136261u;  ///< the filter's output once per step
};

constexpr int FB_BLOCK = 1000;  ///< SID cycles per block

/// clockFn: pf6581_clock_avg or a variant with the same signature (the filter steps every
/// rateDiv cycles on the voices summed over them, the output held); now: a cycle counter
/// (nullptr: no timing)
/// Voices: SidCore, or anything with its write() and clockVoices() (PvCore)
template <class Voices>
inline FilterBenchResult runFilterBench(Voices& sid, pf6581& f, const Write* w, size_t n,
    uint16_t (*clockFn)(pf6581*, const int32_t*, const uint8_t*),
    void (*writeFn)(pf6581*, int, uint8_t), uint32_t (*now)())
{
    struct FilterWrite { uint16_t at; uint8_t reg, value; };
    static int32_t vbuf[FB_BLOCK][3];
    static uint8_t ebuf[FB_BLOCK][3];
    static uint16_t obuf[FB_BLOCK];
    static FilterWrite fw[4096];

    auto fnv = [](uint32_t h, uint32_t x) {
        for (int i = 0; i < 4; i++)
        {
            h = (h ^ (x & 0xff)) * 16777619u;
            x >>= 8;
        }
        return h;
    };

    FilterBenchResult r;
    size_t wi = 0;
    uint32_t pending = n ? w[0].delta : 0;
    const int div = f.p->rateDiv < 1 ? 1 : f.p->rateDiv;
    int phase = 0;
    int32_t acc[3] = {0, 0, 0};
    uint16_t held = 0;
    while (wi < n)
    {
        // the voices for one block, and the filter writes in it
        int nfw = 0;
        int c = 0;
        const uint32_t tv = now ? now() : 0;
        for (; c < FB_BLOCK; c++)
        {
            while (wi < n && pending == 0)
            {
                sid.write(w[wi].reg, w[wi].value);
                if (w[wi].reg >= 0x15 && w[wi].reg <= 0x18 && nfw < 4096)
                    fw[nfw++] = { static_cast<uint16_t>(c), w[wi].reg, w[wi].value };
                wi++;
                pending = wi < n ? w[wi].delta : 0;
            }
            if (wi >= n)
                break;
            sid.clockVoices(vbuf[c], ebuf[c]);
            pending--;
        }
        const int cycles = c;
        if (now)
            r.voiceCycles += now() - tv;

        // the filter (timed)
        const uint32_t t0 = now ? now() : 0;
        int k = 0;
        for (int i = 0; i < cycles; i++)
        {
            while (k < nfw && fw[k].at == i)
            {
                writeFn(&f, fw[k].reg, fw[k].value);
                k++;
            }
            acc[0] += vbuf[i][0];
            acc[1] += vbuf[i][1];
            acc[2] += vbuf[i][2];
            if (++phase == div)
            {
                const uint32_t s0 = now ? now() : 0;
                held = clockFn(&f, acc, ebuf[i]);
                r.stepHash = fnv(r.stepHash, held);
                if (now)
                    r.stepCycles += now() - s0;
                r.steps++;
                acc[0] = acc[1] = acc[2] = 0;
                phase = 0;
            }
            obuf[i] = held;
        }
        while (k < nfw)
        {
            writeFn(&f, fw[k].reg, fw[k].value);
            k++;
        }
        const uint32_t spent = now ? now() - t0 : 0;

        r.sidCycles += cycles;
        r.cpuCycles += spent;
        if (cycles == FB_BLOCK && spent > r.worstBlock)
            r.worstBlock = spent;
        for (int i = 0; i < cycles; i++)
        {
            for (int j = 0; j < 3; j++)
                r.inputHash = fnv(r.inputHash, static_cast<uint32_t>(vbuf[i][j]) ^ (ebuf[i][j] << 24));
            r.outputHash = fnv(r.outputHash, obuf[i]);
        }
    }
    return r;
}

} // namespace picosid

#endif
