/*
 * picosid-grue: the reduced 8580 filter in fixed point.
 *
 * residfp-grue's Filter8580 (Integrator8580: no sqrt, no VCR, a DAC current from the cutoff
 * bits) with the 1K-entry tables of the 6581 port (pfilter6581.h: every 64th entry of the
 * 64K-entry tables, linear in between), and residfp-grue's 8580 terms (measured on chips
 * 15 + 23, 2026-12-14/15):
 *
 *   routeDC         the mixer's DC step per voice routed into the filter
 *   unroutedExcess  an unrouted voice at envelope >= 1 reaches the filter input a little,
 *                   times the number of routed voices
 *   routedThru      a routed voice reaches the mixer past the filter a little
 *   leak            a running oscillator leaks into the mixer, ~5 Hz high-passed; routed
 *                   voices only, weighted by the number of routed voices
 *   volumeDC        the output's DC per volume step (the profile's sample level: how loud
 *                   $D418 samples are)
 *
 * The voices come in as on the board's core 1 (pf6581_clock_sum): the waveform DAC outputs
 * in Q15 (round(oscDAC * 32768)) summed over the rateDiv cycles, without the envelope, and
 * the envelopes of the last cycle. The 8580 terms need the waveform without the envelope
 * (the excess, the leak), so this is the only form. rateDiv 1 is residfp's per-cycle filter.
 *
 * Plain C99, explicit widths. Signed right shifts are arithmetic (as on every target).
 *
 * Copyright 2026 Jarkko Lehti. Based on reSIDfp's filter model (Dag Lem, Antti Lankila,
 * Leandro Nini) and residfp-grue. GPL v2 or later.
 */

#ifndef PICOSID_FILTER8580_H
#define PICOSID_FILTER8580_H

#include <stdint.h>
#include "pfilter6581.h"        /* PF_SHIFT, PF_N, the summer and mixer table sizes */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pf8580_params
{
    /* --- integrators --- */
    int32_t nVgt;                   /* Vref * cp - Vth, normalized (the filter curve) */
    int32_t capHp, capBp;           /* 1/C relative to nominal, Q16, times rateDiv */
    int32_t rateDiv;                /* SID cycles per filter step (1 = every cycle) */
    /* --- voices: input = clamp((v * k + dc) >> 27), v Q15 (the mixer's is the same) --- */
    int32_t voiceK;                 /* Q12 */
    int32_t pad0;
    int64_t voiceDC;                /* Q27 (Vref for every envelope value) */
    int32_t extFilt, extMix;        /* EXT IN (silent) routed to the summer / the mixer */
    /* --- the 8580 terms (0 = off) --- */
    int32_t routeDC;                /* mixer units per routed voice */
    int32_t volumeDC;               /* output units per volume step */
    int32_t unroutedExcess;         /* Q20: of the full-level waveform (envFull) */
    int32_t routedThru;             /* Q20 */
    int32_t leakThru;               /* Q20 */
    int32_t leakAlpha;              /* the leak's 1-pole low-pass per filter step, Q31 */
    int32_t leakCount[4];           /* Q12, by the number of routed voices */
    float envFull;                  /* the envelope DAC at 255 */
    int32_t pad1;
    /* --- tables (16-bit normalized voltages, 0 = vmin, 65535 = vmax) --- */
    uint16_t opampRev[PF_N];
    uint16_t nDac[2048];            /* FC -> the DAC's current factor (2^17 scale) */
    uint16_t summer[PF_SUMMER_SIZE];
    uint16_t mixer[PF_MIXER_SIZE];
    uint16_t resonance[16][PF_N];
    uint16_t volume[16][PF_N];
} pf8580_params;

typedef struct pf8580_integrator
{
    int32_t vx, vc;
} pf8580_integrator;

typedef struct pf8580
{
    const pf8580_params *p;
    pf8580_integrator hp, bp;       /* hp turns Vhp into Vbp, bp Vbp into Vlp */
    int32_t Vhp, Vbp, Vlp;
    int32_t nDac;                   /* the cutoff's current factor */
    uint16_t fc;
    uint8_t vol, resN;
    uint8_t filt1, filt2, filt3, filtE, lp, bp_, hp_, voice3off;
    int nRouted;                    /* filt1 + filt2 + filt3 */
    const uint16_t *res, *volume;
    const uint16_t *summer, *mixer;
    int32_t sumTop, mixTop;         /* the largest index of the current summer / mixer */
    int32_t w12;                    /* 4096 / rateDiv: a waveform sum to the average << 12 */
    int32_t leakLp[3];              /* the leak's low-pass, Q15 << 12 */
    int64_t kLeak;                  /* leak units per (Q15 << 12) waveform, Q40 */
    int32_t kExcess, kThruFull;     /* per waveform sum, Q27: excess at envFull; thru at 1 */
    /* per envelope value: envDAC[env] * voiceK / rateDiv (pf8580_set_env_dac) */
    int32_t kVoiceE[256];
    int32_t kThruE[256];            /* ... times routedThru */
} pf8580;

/* p must stay valid while the filter is used. Registers 0, the integrators at rest. The
 * envelope factors stay (pf8580_set_env_dac: once, and after a new profile). */
void pf8580_init(pf8580 *f, const pf8580_params *p);
/* A write to a SID register ($15-$18 matter; others are ignored). */
void pf8580_write(pf8580 *f, int reg, uint8_t value);
/* The parameters changed (a new profile): redo what the registers derive from them. */
void pf8580_refresh(pf8580 *f);
/* The voices' envelope DAC (init and refresh leave the factors). */
void pf8580_set_env_dac(pf8580 *f, const float envDAC[256]);
/* One filter step (rateDiv SID cycles): wsum = the waveform DAC outputs in Q15 summed over
 * the cycles, env = the envelopes in the last one. Returns the output, unsigned 16 bit. */
uint16_t pf8580_clock_sum(pf8580 *f, const int32_t wsum[3], const uint8_t env[3]);

#ifdef __cplusplus
}
#endif

#endif
