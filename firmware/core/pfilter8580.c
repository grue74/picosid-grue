/*
 * picosid-grue: the reduced 8580 filter in fixed point. See pfilter8580.h.
 *
 * Copyright 2026 Jarkko Lehti. Based on reSIDfp's filter model (Dag Lem, Antti Lankila,
 * Leandro Nini) and residfp-grue. GPL v2 or later.
 *
 * Reduced and sped up the same way as the 6581's (pfilter6581.c, "WHY IT IS SHAPED THIS
 * WAY"): 1K-entry tables with linear interpolation, integers per step, the board's step
 * once per frame in scratch X.
 */

#include "pfilter8580.h"

#include <math.h>

#ifndef PF_FAST
#define PF_FAST
#endif
/* the board's: core 1's step (pf_fast.h puts it in scratch X) */
#ifndef PF_FAST_SUM
#define PF_FAST_SUM PF_FAST
#endif

#if defined(__GNUC__)
#define PF_INLINE static inline __attribute__((always_inline))
#else
#define PF_INLINE static inline
#endif

/* as pfilter6581.c: summer (2..6 inputs) and mixer (0..7 inputs) table offsets */
#if PF_AVGIDX
static const int32_t summerOffset8580[7] = { 0, 0, 0, PF_N, 2 * PF_N, 3 * PF_N, 4 * PF_N };
static const int32_t mixerOffset8580[8] = {
    0, 2, 2 + PF_N, 2 + 2 * PF_N, 2 + 3 * PF_N, 2 + 4 * PF_N, 2 + 5 * PF_N, 2 + 6 * PF_N };
#else
static const int32_t summerOffset8580[7] = {
    0, 0, 0,
    2 * (PF_N - 1) + 1,
    5 * (PF_N - 1) + 2,
    9 * (PF_N - 1) + 3,
    14 * (PF_N - 1) + 4,
};
static const int32_t mixerOffset8580[8] = {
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

PF_INLINE int32_t clamp16(int32_t x)
{
    return x < 0 ? 0 : (x > 65535 ? 65535 : x);
}

PF_INLINE int32_t clampTop(int32_t x, int32_t top)
{
    return x < 0 ? 0 : (x > top ? top : x);
}

/* a 64K-entry table stored as every 64th entry: linear in between, rounded */
PF_INLINE int32_t lerp16(const uint16_t *t, int32_t i)
{
    const int32_t k = i >> PF_SHIFT;
    const int32_t fr = i & ((1 << PF_SHIFT) - 1);
    const int32_t a = t[k];
    return a + (((t[k + 1] - a) * fr + (1 << (PF_SHIFT - 1))) >> PF_SHIFT);
}

/* a summer or mixer table with n inputs at index i (the sum of the inputs) */
PF_INLINE int32_t lerpN(const uint16_t *t, int32_t i, int n)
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

/* x >> s, rounded to nearest (ties up) */
PF_INLINE int32_t rshr64(int64_t x, int s)
{
    return (int32_t)((x + ((int64_t)1 << (s - 1))) >> s);
}

/*
 * One integrator: residfp's Integrator8580::solve. The DAC transistor's current in the
 * triode or saturation mode (no sqrt, no VCR), the capacitor, then its op-amp.
 */
PF_INLINE int32_t solve(const pf8580_params *p, pf8580_integrator *g, int32_t vi,
                        int32_t nDac, int32_t cap)
{
    const uint32_t Vgst = (uint32_t)(p->nVgt - g->vx);
    const uint32_t Vgdt = vi < p->nVgt ? (uint32_t)(p->nVgt - vi) : 0u;
    const int32_t d = (int32_t)(Vgst * Vgst - Vgdt * Vgdt) >> 15;
    const int32_t dq = (int32_t)(((int64_t)nDac * d) >> 4);
    g->vc += cap == (1 << 16) ? dq : (int32_t)(((int64_t)dq * cap) >> 16);
    g->vx = lerp16(p->opampRev, clamp16((g->vc >> 15) + 32768));
    return g->vx - (g->vc >> 14);
}

static void updateMixing(pf8580 *f)
{
    int nSum = 0, nMix = 0;
    if (f->filt1) nSum++; else nMix++;
    if (f->filt2) nSum++; else nMix++;
    if (f->filt3) nSum++; else if (!f->voice3off) nMix++;
    if (f->filtE) nSum++; else nMix++;
    if (f->lp) nMix++;
    if (f->bp_) nMix++;
    if (f->hp_) nMix++;
    f->nRouted = f->filt1 + f->filt2 + f->filt3;
    f->summer = f->p->summer + summerOffset8580[nSum + 2];
    f->sumTop = ((nSum + 2) << 16) - 1;
    f->mixer = f->p->mixer + mixerOffset8580[nMix];
    f->mixTop = nMix == 0 ? 0 : (nMix << 16) - 1;
}

void pf8580_refresh(pf8580 *f)
{
    const pf8580_params *p = f->p;
    const int32_t d = p->rateDiv > 1 ? p->rateDiv : 1;
    f->w12 = (4096 + d / 2) / d;
    f->nDac = p->nDac[f->fc];
    f->res = p->resonance[f->resN];
    f->volume = p->volume[f->vol];
    /* (N16 * voice range) per unit of waveform = voiceK / 4096; a waveform sum in Q15 over
     * d cycles is d * 32768 per unit: so a factor x per unit is x * voiceK / d in Q27 */
    f->kExcess = (int32_t)lround((double)p->unroutedExcess / 1048576.0 * p->envFull
                                 * p->voiceK / d);
    f->kThruFull = (int32_t)lround((double)p->routedThru / 1048576.0 * p->voiceK / d);
    /* the leak: (Q15 << 12) per unit is 2^27; x per unit in Q40 is x * 2^13 */
    f->kLeak = llround((double)p->leakThru / 1048576.0 * p->voiceK / 4096.0 * p->envFull
                       * 8192.0);
    updateMixing(f);
}

void pf8580_init(pf8580 *f, const pf8580_params *p)
{
    f->p = p;
    f->hp.vx = f->hp.vc = 0;
    f->bp.vx = f->bp.vc = 0;
    f->Vhp = f->Vbp = f->Vlp = 0;
    f->fc = 0;
    f->vol = f->resN = 0;
    f->filt1 = f->filt2 = f->filt3 = f->filtE = 0;
    f->lp = f->bp_ = f->hp_ = f->voice3off = 0;
    f->leakLp[0] = f->leakLp[1] = f->leakLp[2] = 0;
    pf8580_refresh(f);
}

void pf8580_set_env_dac(pf8580 *f, const float envDAC[256])
{
    const pf8580_params *p = f->p;
    const double d = p->rateDiv > 1 ? p->rateDiv : 1;
    for (int e = 0; e < 256; e++)
    {
        const double x = envDAC[e] / d;
        f->kVoiceE[e] = (int32_t)(x * p->voiceK + 0.5);
        f->kThruE[e] = (int32_t)lround(x * p->voiceK * (p->routedThru / 1048576.0));
    }
}

void pf8580_write(pf8580 *f, int reg, uint8_t value)
{
    switch (reg)
    {
    case 0x15:
        f->fc = (uint16_t)((f->fc & 0x7f8) | (value & 0x007));
        f->nDac = f->p->nDac[f->fc];
        break;
    case 0x16:
        f->fc = (uint16_t)((value << 3 & 0x7f8) | (f->fc & 0x007));
        f->nDac = f->p->nDac[f->fc];
        break;
    case 0x17:
        f->resN = (value >> 4) & 0x0f;
        f->res = f->p->resonance[f->resN];
        f->filt1 = (value & 0x01) != 0;
        f->filt2 = (value & 0x02) != 0;
        f->filt3 = (value & 0x04) != 0;
        f->filtE = (value & 0x08) != 0;
        updateMixing(f);
        break;
    case 0x18:
        f->vol = value & 0x0f;
        f->volume = f->p->volume[f->vol];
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

PF_INLINE int32_t voiceIn(int32_t w, int32_t kE, int64_t dc)
{
    return clamp16((int32_t)(((int64_t)w * kE + dc) >> 27));
}

PF_FAST_SUM uint16_t pf8580_clock_sum(pf8580 *f, const int32_t wsum[3], const uint8_t env[3])
{
    const pf8580_params *p = f->p;
    const int64_t dc = p->voiceDC;
    const uint8_t routed[3] = { f->filt1, f->filt2, f->filt3 };
    const int nr = f->nRouted;

    /* the summer: routed voices, EXT IN, the lowpass and the resonance feedback, and (with
     * a voice routed) the unrouted voices' excess */
    int32_t Vsum = f->Vlp + lerp16(f->res, clamp16(f->Vbp));
    if (f->filtE)
        Vsum += p->extFilt;
    int64_t excess = 0;
    for (int i = 0; i < 3; i++)
    {
        if (routed[i])
            Vsum += voiceIn(wsum[i], f->kVoiceE[env[i]], dc);
        else if (env[i])
            excess += (int64_t)wsum[i];
    }
    if (nr && p->unroutedExcess)
        Vsum += rshr64(excess * f->kExcess * nr, 27);

    /* the filter */
    f->Vhp = lerpN(f->summer, clampTop(Vsum, f->sumTop), (f->sumTop + 1) >> 16);
    f->Vbp = solve(p, &f->hp, f->Vhp, f->nDac, p->capHp);
    f->Vlp = solve(p, &f->bp, f->Vbp, f->nDac, p->capBp);

    /* the mixer: unrouted voices, EXT IN, the selected filter outputs; the switch DC and
     * the routed voices past the filter */
    int32_t Vmix = 0;
    int64_t thru = 0;
    if (!f->filt1) Vmix += voiceIn(wsum[0], f->kVoiceE[env[0]], dc);
    else thru += (int64_t)wsum[0] * f->kThruE[env[0]];
    if (!f->filt2) Vmix += voiceIn(wsum[1], f->kVoiceE[env[1]], dc);
    else thru += (int64_t)wsum[1] * f->kThruE[env[1]];
    if (!f->filt3) { if (!f->voice3off) Vmix += voiceIn(wsum[2], f->kVoiceE[env[2]], dc); }
    else thru += (int64_t)wsum[2] * f->kThruE[env[2]];
    if (!f->filtE) Vmix += p->extMix;
    if (f->lp) Vmix += f->Vlp;
    if (f->bp_) Vmix += f->Vbp;
    if (f->hp_) Vmix += f->Vhp;
    Vmix += p->routeDC * nr;
    if (p->routedThru)
        Vmix += rshr64(thru, 27);
    Vmix = clampTop(Vmix, f->mixTop);

    /* the oscillator leak: each waveform less its ~5 Hz low-pass, the routed ones */
    if (p->leakThru)
    {
        int64_t s = 0;
        for (int i = 0; i < 3; i++)
        {
            const int32_t w = wsum[i] * f->w12;             /* the average, Q15 << 12 */
            int32_t lp = f->leakLp[i];
            lp += (int32_t)(((int64_t)(w - lp) * p->leakAlpha) >> 31);
            f->leakLp[i] = lp;
            if (routed[i])
                s += w - lp;
        }
        const int64_t t = s * f->kLeak;                     /* Q40 */
        Vmix = clampTop(Vmix + rshr64((t >> 12) * p->leakCount[nr], 40), f->mixTop);
    }

    /* the mixer op-amp, the volume, the sample level */
    int32_t out = lerp16(f->volume, lerpN(f->mixer, Vmix, (f->mixTop + 1) >> 16));
    if (p->volumeDC)
    {
        out += p->volumeDC * f->vol;
        out = out < 0 ? 0 : (out > 65535 ? 65535 : out);
    }
    return (uint16_t)out;
}
