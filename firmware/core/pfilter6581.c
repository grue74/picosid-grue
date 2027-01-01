/*
 * picosid-grue: the reduced 6581 filter in fixed point. See pfilter6581.h.
 *
 * Copyright 2026 Jarkko Lehti. Based on reSIDfp's filter model (Dag Lem, Antti Lankila,
 * Leandro Nini) and residfp-grue. GPL v2 or later.
 *
 * WHY IT IS SHAPED THIS WAY
 *
 * residfp's filter needs 6-7 MB of tables and floating-point solving per cycle; the board
 * has 520 KB of RAM and one core for the filter. What was dropped or changed was chosen by
 * listening tests against the full model (docs/next-steps.md, section B):
 *  - Tables of 1K entries with linear interpolation instead of 64K: inaudible.
 *  - No op-amp load, and the gate voltage from a per-profile table instead of a solver:
 *    inaudible, as long as the chip's threshold offset stays in (it does: the table is
 *    built from the shifted Vddt, so it costs nothing per cycle).
 *  - Kept, because removing them is clearly audible: the summer's input spread (the
 *    distortion; exact integer math here, no divisions, one square root) and the full
 *    profile data.
 * And for speed:
 *  - Integers only per cycle, written so that each line maps to one hardware operation
 *    (meant as the reference for an FPGA version, which is parked: the tables don't fit
 *    the U2+'s block RAM, docs/next-steps.md section D).
 *  - The square roots of the spreads use the FPU on the board (PF_FPU_SQRT,
 *    pfilter6581_fpu.c): VSQRT and a fix-up give the exact integer root. The first bench
 *    took the whole step from 1643 to 905 CPU cycles per SID cycle that way.
 *  - The board runs the filter once per frame of rateDiv SID cycles, on the voices summed
 *    over the frame (pf6581_clock_sum): the envelope and the 1/rateDiv of the average are
 *    one factor per envelope value (kVoiceE, kMixE), so a voice costs one multiply.
 *  - The per-cycle code goes where PF_FAST puts it: on the board scratch X, core 1's own
 *    RAM bank, so its instruction fetches never wait behind the table reads.
 */

#include "pfilter6581.h"

/* PF_FAST: where the per-cycle functions go (e.g. a scratch RAM bank on the RP2350, so
 * their instruction fetches don't wait on the table reads); nothing by default */
#ifndef PF_FAST
#define PF_FAST
#endif
/* the integer hand-off's step (the board's); by default with the others */
#ifndef PF_FAST_SUM
#define PF_FAST_SUM PF_FAST
#endif

/* the per-cycle helpers, inlined into the step (no call overhead) */
#if defined(__GNUC__)
#define PF_INLINE static inline __attribute__((always_inline))
#else
#define PF_INLINE static inline
#endif

/* Offsets of the summer (2..6 inputs) and mixer (0..7 inputs) tables */
#if PF_AVGIDX
static const int32_t summerOffset[7] = { 0, 0, 0, PF_N, 2 * PF_N, 3 * PF_N, 4 * PF_N };
static const int32_t mixerOffset[8] = {
    0, 2, 2 + PF_N, 2 + 2 * PF_N, 2 + 3 * PF_N, 2 + 4 * PF_N, 2 + 5 * PF_N, 2 + 6 * PF_N };
#else
static const int32_t summerOffset[7] = {
    0, 0,                                       /* (no 0 or 1 input summer) */
    0,
    2 * (PF_N - 1) + 1,
    5 * (PF_N - 1) + 2,
    9 * (PF_N - 1) + 3,
    14 * (PF_N - 1) + 4,
};
static const int32_t mixerOffset[8] = {
    0,
    2,
    2 + 1 * (PF_N - 1) + 1,
    2 + 3 * (PF_N - 1) + 2,
    2 + 6 * (PF_N - 1) + 3,
    2 + 10 * (PF_N - 1) + 4,
    2 + 15 * (PF_N - 1) + 5,
    2 + 21 * (PF_N - 1) + 6,
};
#endif

static inline int32_t clamp16(int32_t x)
{
    return x < 0 ? 0 : (x > 65535 ? 65535 : x);
}

/* A table lookup with linear interpolation between the stored entries (every 64th of the
 * 64K-entry original): t[k] + (t[k+1] - t[k]) * f / 64, rounded. */
static inline int32_t lerp16(const uint16_t *t, int32_t i)
{
    const int32_t k = i >> PF_SHIFT;
    const int32_t f = i & ((1 << PF_SHIFT) - 1);
    const int32_t a = t[k];
    return a + (((t[k + 1] - a) * f + (1 << (PF_SHIFT - 1))) >> PF_SHIFT);
}

/* a summer or mixer table with n inputs at index i (the sum of the inputs) */
static inline int32_t lerpN(const uint16_t *t, int32_t i, int n)
{
#if PF_AVGIDX
    if (n <= 1)
        return n == 0 ? t[0] : lerp16(t, i);
    const int32_t step = n << PF_SHIFT;
    const int32_t k = i / step, fr = i - k * step;
    const int32_t a = t[k];
    return a + ((t[k + 1] - a) * fr + step / 2) / step;
#else
    (void)n;
    return lerp16(t, i);
#endif
}

static inline int32_t lerp32(const int32_t *t, int32_t i)
{
    const int32_t k = i >> PF_SHIFT;
    const int32_t f = i & ((1 << PF_SHIFT) - 1);
    const int32_t a = t[k];
    return a + (((t[k + 1] - a) * f + (1 << (PF_SHIFT - 1))) >> PF_SHIFT);
}

#ifdef PF_FPU_SQRT
#include <math.h>

/*
 * The same result with the FPU (Cortex-M33: VSQRT, single precision): the top 32 bits of
 * x (an even shift) give the root within 1, and one integer step each way makes it exact.
 * Tested equal to the bit-by-bit version on 40 million inputs below 2^41 (2026-12-17).
 */
PF_INLINE uint32_t isqrt64(uint64_t x)
{
    /* the even shift that leaves 32 bits: from the leading zeros of the top word */
    const uint32_t hi = (uint32_t)(x >> 32);
    const int sh = hi ? (33 - __builtin_clz(hi)) & ~1 : 0;
    /* scaled back in float, before rounding down (a shift after it would scale the error) */
    uint32_t r = (uint32_t)(sqrtf((float)(uint32_t)(x >> sh)) * (float)(1u << (sh >> 1)));
    if ((uint64_t)r * r > x)
        r--;
    else if ((uint64_t)(r + 1) * (r + 1) <= x)
        r++;
    return r;
}
#else
PF_INLINE uint32_t isqrt64(uint64_t x)
{
    /* bit by bit (one compare and subtract per result bit) */
    uint64_t r = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > x)
        bit >>= 2;
    while (bit)
    {
        if (x >= r + bit)
        {
            x -= r + bit;
            r = (r >> 1) + bit;
        }
        else
        {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}
#endif

uint32_t pf_isqrt64(uint64_t x)
{
    return isqrt64(x);
}

/*
 * The summer and mixer tables treat their n inputs as one transistor fed the average.
 * Each input transistor really conducts ~ (Vddt - v_k)^2, so the effective input v' has
 *   (Vddt - v')^2 = (Vddt - avg)^2 + strength * spread / n,  spread = sum (v_k - avg)^2.
 * Multiplied by n^2 everything is an integer (no averages, no divisions):
 *   (n Vddt - n v')^2 = B^2 + strength * (n Q - sum^2),  B = n Vddt - sum, Q = sum v_k^2,
 * and n v' (the table index) = n Vddt - sqrt(...). With no spread it is exactly sum.
 */
PF_INLINE int32_t spread_index(int64_t q, int n, int32_t sum, int32_t strength, int32_t vddt)
{
    const int64_t var = (int64_t)n * q - (int64_t)sum * sum;   /* n^2 x mean deviation^2 */
    const int64_t b = (int64_t)n * vddt - sum;
    const uint64_t s = (uint64_t)(b * b) + (uint64_t)((var * strength) >> 12);
    uint32_t r = isqrt64(s);
    if (s - (uint64_t)r * r > r)
        r++;                        /* rounded to nearest */
    int32_t idx = n * vddt - (int32_t)r;
    const int32_t top = (n << 16) - 1;
    return idx < 0 ? 0 : (idx > top ? top : idx);
}

int32_t pf_spread_index(const int32_t *in, int n, int32_t sum, int32_t strength, int32_t vddt)
{
    int64_t q = 0;
    for (int k = 0; k < n; k++)
        q += (int64_t)in[k] * in[k];
    return spread_index(q, n, sum, strength, vddt);
}

/*
 * One integrator (the VCR, the "snake" beside it, the capacitor and its op-amp), as
 * residfp's Integrator6581::solveVth without the memo: the gate voltage comes from the
 * per-profile table instead of a sqrt.
 */
PF_INLINE int32_t solve(const pf6581_params *p, pf6581_integrator *g, int32_t vi,
                            uint64_t vwTerm, int32_t capScale)
{
    const int32_t Vgst = p->nVddt > g->vx ? p->nVddt - g->vx : 0;
    const int32_t Vgdt = p->nVddt > vi ? p->nVddt - vi : 0;
    const int64_t Vgst2 = (int64_t)Vgst * Vgst;
    const int64_t Vgdt2 = (int64_t)Vgdt * Vgdt;

    /* snake current, triode mode (scaled m * 2^30) */
    const int32_t iSnake = (int32_t)(((int64_t)p->snakeK * ((Vgst2 - Vgdt2) >> 15)) >> 6);

    /* VCR gate voltage: Vg = Vddt - sqrt(((Vddt - Vw)^2 + Vgdt^2) / 2) */
    int32_t gi = (int32_t)((vwTerm + (uint64_t)(Vgdt2 >> 1)) >> 16);
    if (gi > p->vgMaxIndex)
        gi = p->vgMaxIndex;
    const int32_t vg = gi < PF_VG_HEAD ? p->vcrVgHead[gi] : lerp32(p->vcrVg, gi);
    const int32_t kVgt = (vg - p->nVt) - p->nVmin;

    /* VCR current, EKV model: forward minus reverse (scaled m * 2^30) */
    const int32_t vs = clamp16(kVgt - g->vx + 32768);
    const int32_t vd = clamp16(kVgt - vi + 32768);
    const uint32_t iF = (uint32_t)lerp16(p->vcrIds, vs) << 15;
    const uint32_t iR = (uint32_t)lerp16(p->vcrIds, vd) << 15;
    const int32_t iVcr = (int32_t)(iF - iR);

    /* capacitor charge, then the op-amp: vx = g(vc) */
    const int32_t dq = iSnake + iVcr;
    g->vc += capScale == (1 << 16) ? dq : (int32_t)(((int64_t)dq * capScale) >> 16);
    g->vx = lerp16(p->opampRev, clamp16((g->vc >> 15) + 32768));
    return g->vx - (g->vc >> 14);
}

/* a voice at the summer or the mixer: clamp((v * k + dc) >> 27) */
static inline int32_t voiceIn(int32_t v, int32_t k, int64_t dc)
{
    return clamp16((int32_t)(((int64_t)v * k + dc) >> 27));
}

static void updateMixing(pf6581 *f)
{
    int nSum = 0, nMix = 0;
    if (f->filt1) nSum++; else nMix++;
    if (f->filt2) nSum++; else nMix++;
    if (f->filt3) nSum++; else if (!f->voice3off) nMix++;
    if (f->filtE) nSum++; else nMix++;
    if (f->lp) nMix++;
    if (f->bp_) nMix++;
    if (f->hp_) nMix++;
    f->nSum = nSum + 2;
    f->nMix = nMix;
    f->mixRouteDC = f->p->routeDC * (f->filt1 + f->filt2 + f->filt3);
    f->summer = f->p->summer + summerOffset[nSum + 2];
    f->mixer = f->p->mixer + mixerOffset[nMix];
}

static void updateCutoff(pf6581 *f)
{
    const int64_t d = (int64_t)f->p->nVddt - f->p->fcDac[f->fc];
    f->vwTerm = (uint64_t)(d * d) >> 1;
}

void pf6581_refresh(pf6581 *f)
{
    const uint32_t d = f->p->rateDiv > 1 ? (uint32_t)f->p->rateDiv : 1u;
    f->avgMul = d > 1 ? (uint32_t)((((uint64_t)1 << 32) + d - 1) / d) : 0u;
    updateCutoff(f);
    updateMixing(f);
}

void pf6581_init(pf6581 *f, const pf6581_params *p)
{
    f->p = p;
    f->hp.vx = f->hp.vc = 16384;
    f->bp.vx = f->bp.vc = 16384;
    f->Vhp = f->Vbp = f->Vlp = 0;
    f->fc = 0;
    f->filt1 = f->filt2 = f->filt3 = f->filtE = 0;
    f->lp = f->bp_ = f->hp_ = f->voice3off = 0;
    f->res = p->resonance[0];
    f->vol = p->volume[0];
    pf6581_refresh(f);
}

void pf6581_write(pf6581 *f, int reg, uint8_t value)
{
    switch (reg)
    {
    case 0x15:
        f->fc = (uint16_t)((f->fc & 0x7f8) | (value & 0x007));
        updateCutoff(f);
        break;
    case 0x16:
        f->fc = (uint16_t)((value << 3 & 0x7f8) | (f->fc & 0x007));
        updateCutoff(f);
        break;
    case 0x17:
        f->res = f->p->resonance[(value >> 4) & 0x0f];
        f->filt1 = (value & 0x01) != 0;
        f->filt2 = (value & 0x02) != 0;
        f->filt3 = (value & 0x04) != 0;
        f->filtE = (value & 0x08) != 0;
        updateMixing(f);
        break;
    case 0x18:
        f->vol = f->p->volume[value & 0x0f];
        f->lp = (value & 0x10) != 0;
        f->bp_ = (value & 0x20) != 0;
        f->hp_ = (value & 0x40) != 0;
        f->voice3off = (value & 0x80) != 0;
        updateMixing(f);
        break;
    default:
        break;
    }
}

/* sum mode: v = the waveform sums (Q15, rateDiv cycles), the envelope's factor from the
 * table, kE = envDAC[env] * k / rateDiv: (wsum * kE + dc) >> 27 = (avg * env * k + dc) >> 27 */
PF_INLINE int32_t voiceInSum(int32_t w, int32_t kE, int64_t dc)
{
    return clamp16((int32_t)(((int64_t)w * kE + dc) >> 27));
}

PF_INLINE uint16_t step(pf6581 *f, const int32_t v[3], const uint8_t env[3], const int sumMode)
{
    const pf6581_params *p = f->p;
#define PF_VIN(i, k, dc, kE) (sumMode ? voiceInSum(v[i], f->kE[env[i]], p->dc[env[i]]) \
                                      : voiceIn(v[i], p->k, p->dc[env[i]]))

    /* Each input is added to the count, the sum and the sum of squares as it comes (the
     * spread needs both sums): no arrays, no loops. */
#define PF_ADD(x) do { const int32_t x_ = (x); n++; sum += x_; q += (int64_t)x_ * x_; } while (0)

    /* the summer: routed voices, EXT IN, the lowpass and the resonance feedback */
    int n = 0;
    int32_t sum = 0;
    int64_t q = 0;
    if (f->filt1) PF_ADD(PF_VIN(0, voiceK, voiceDC, kVoiceE));
    if (f->filt2) PF_ADD(PF_VIN(1, voiceK, voiceDC, kVoiceE));
    if (f->filt3) PF_ADD(PF_VIN(2, voiceK, voiceDC, kVoiceE));
    if (f->filtE) PF_ADD(p->extFilt);
    PF_ADD(f->Vlp);
    PF_ADD(lerp16(f->res, clamp16(f->Vbp)));
    if (p->summerSpread)
        sum = spread_index(q, n, sum, p->summerSpread, p->spreadVddt);
    else
    {
        const int32_t top = (n << 16) - 1;
        sum = sum < 0 ? 0 : (sum > top ? top : sum);
    }

    /* the filter */
    f->Vhp = lerpN(f->summer, sum, f->nSum);
    f->Vbp = solve(p, &f->hp, f->Vhp, f->vwTerm, p->capHp);
    f->Vlp = solve(p, &f->bp, f->Vbp, f->vwTerm, p->capBp);

    /* the mixer: unrouted voices, EXT IN and the selected filter outputs */
    n = 0;
    int32_t mix = 0;
    q = 0;
#undef PF_ADD
#define PF_ADD(x) do { const int32_t x_ = (x); n++; mix += x_; q += (int64_t)x_ * x_; } while (0)
    if (!f->filt1) PF_ADD(PF_VIN(0, mixK, mixDC, kMixE));
    if (!f->filt2) PF_ADD(PF_VIN(1, mixK, mixDC, kMixE));
    if (!f->filt3 && !f->voice3off) PF_ADD(PF_VIN(2, mixK, mixDC, kMixE));
    if (!f->filtE) PF_ADD(p->extMix);
    if (f->lp) PF_ADD(f->Vlp);
    if (f->bp_) PF_ADD(f->Vbp);
    if (f->hp_) PF_ADD(f->Vhp);
#undef PF_ADD
    if (p->mixerSpread && n > 1)
        mix = spread_index(q, n, mix, p->mixerSpread, p->spreadVddt);
    mix += f->mixRouteDC;           /* the DC step of the voices routed into the filter */
    {
        const int32_t top = n == 0 ? 0 : (n << 16) - 1;
        mix = mix < 0 ? 0 : (mix > top ? top : mix);
    }

    /* the mixer op-amp, then the volume */
    return (uint16_t)lerp16(f->vol, lerpN(f->mixer, mix, f->nMix));
#undef PF_VIN
}

PF_FAST uint16_t pf6581_clock(pf6581 *f, const int32_t v[3], const uint8_t env[3])
{
    return step(f, v, env, 0);
}

PF_FAST_SUM uint16_t pf6581_clock_sum(pf6581 *f, const int32_t wsum[3], const uint8_t env[3])
{
    return step(f, wsum, env, 1);
}

void pf6581_set_env_dac(pf6581 *f, const float envDAC[256])
{
    const double d = f->p->rateDiv > 1 ? f->p->rateDiv : 1;
    for (int e = 0; e < 256; e++)
    {
        const double x = envDAC[e] / d;
        f->kVoiceE[e] = (int32_t)(x * f->p->voiceK + 0.5);
        f->kMixE[e] = (int32_t)(x * f->p->mixK + 0.5);
    }
}

PF_FAST uint16_t pf6581_clock_avg(pf6581 *f, const int32_t vsum[3], const uint8_t env[3])
{
    const int32_t d = f->p->rateDiv;
    if (d <= 1)
        return pf6581_clock(f, vsum, env);
    /* (|sum| + d/2) / d, rounded to nearest, ties away from zero. As a multiplication by
     * ceil(2^32 / d): exact while |sum| < 2^24 and d <= 8 (the sums stay below 2^19) */
    int32_t v[3];
    for (int i = 0; i < 3; i++)
    {
        const int32_t s = vsum[i];
        const uint32_t a = (uint32_t)(s >= 0 ? s : -s) + (uint32_t)(d >> 1);
        const int32_t q = (int32_t)(((uint64_t)a * f->avgMul) >> 32);
        v[i] = s >= 0 ? q : -q;
    }
    return pf6581_clock(f, v, env);
}
