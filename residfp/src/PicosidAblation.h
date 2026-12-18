/*
 * picosid-grue: switches for the ablation study (docs/notes.md section 5). Each switch
 * removes or simplifies one feature of the 6581 filter model, so the full model can be
 * rendered with and without it and the difference judged by ear.
 *
 * All off by default: then residfp behaves exactly as residfp-grue.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_ABLATION_H
#define PICOSID_ABLATION_H

#include <cstdint>

namespace reSIDfp
{

class Voice;

struct Ablation
{
    bool noSummerSpread = false;    ///< summer spread off (a double sqrt per cycle)
    bool noMixerSpread = false;     ///< mixer spread off (a double sqrt per cycle)
    bool noOpampLoad = false;       ///< op-amp loading off (float divides, 3 per cycle)
    bool floatSpread = false;       ///< the spreads in single precision (the M33 FPU)
    bool fastSolve = false;         ///< the integrators' plain solve() instead of solveVth()
    int filterDivider = 1;          ///< the filter runs every Nth cycle (N times the charge)
    bool timeFilter = false;        ///< count the host CPU's cycles in Filter::clock (x86)
    unsigned long long filterTicks = 0, filterCalls = 0;
    /// the fixed-point filter (firmware/core/filter6581) in place of Filter::clock: it gets
    /// the three voices and every register write (nullptr = the residfp filter)
    uint16_t (*fixedClock)(Voice* voices) = nullptr;
    void (*fixedWrite)(int reg, uint8_t value) = nullptr;
};

extern Ablation ablation;

} // namespace reSIDfp

#endif
