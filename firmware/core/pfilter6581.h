/*
 * picosid-grue: the reduced 6581 filter in fixed point (docs/next-steps.md B3).
 *
 * The "cheap" model of the ablation study (no op-amp load, 1K-entry tables with linear
 * interpolation, the filter at full rate), in integer arithmetic only: no floats in the
 * per-cycle code. The same code is the reference for the PD-SID firmware (core 1) and for
 * a later VHDL filter, so every line is meant to map to one hardware operation.
 *
 * Unlike the ablation's "cheap" variant, the chip's threshold voltage offset is kept: the
 * VCR gate table is built per profile from the shifted Vddt, which costs nothing per
 * cycle (the plain solve() ignores the offset, and profiles with a large one sound
 * clearly different without it).
 *
 * The tables come from residfp's full model (every 64th entry of its 64K-entry tables);
 * building them natively on the board is a separate step. The parameter block is plain
 * data: whoever builds it (the host exporter, later the board's profile loader) fills
 * every field.
 *
 * Plain C99, explicit widths. Signed right shifts are arithmetic (as on every target).
 *
 * Copyright 2026 Jarkko Lehti. Based on reSIDfp's filter model (Dag Lem, Antti Lankila,
 * Leandro Nini) and residfp-grue. GPL v2 or later.
 */

#ifndef PICOSID_FILTER6581_H
#define PICOSID_FILTER6581_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A 64K-entry table stored as every 64th entry, plus the last one (linear in between).
 * A build may set another step (host experiments for the FPGA: 8 = every 256th). */
#ifndef PF_SHIFT
#define PF_SHIFT 6
#endif
#define PF_N ((1 << (16 - PF_SHIFT)) + 1)

/* The VCR gate table: indices up to Vddt^2 / 2^16 with the largest Vddt (Vth offset
 * -0.5 V), in 2^PF_SHIFT-steps (1200 at 64). */
#define PF_VG_N ((1200 << 6) >> PF_SHIFT)
/* ... and its head at full resolution: a sqrt is too steep near 0 for 64-wide steps
 * (interpolated, up to 512 off below index 64, 37 below 128; with this, 2 at most) */
#define PF_VG_HEAD 1024

/* summer: 2..6 inputs, (n << 10) + 1 entries each; mixer: 0..7 inputs (0: 2 entries).
 * PF_AVGIDX (a host experiment for the FPGA's block RAM): PF_N entries for every input
 * count, indexed by the average of the inputs (the sum / n) instead of the sum. */
#ifndef PF_AVGIDX
#define PF_AVGIDX 0
#endif
#if PF_AVGIDX
#define PF_SUMMER_SIZE (5 * PF_N)
#define PF_MIXER_SIZE (2 + 7 * PF_N)
#else
#define PF_SUMMER_SIZE ((2 + 3 + 4 + 5 + 6) * (PF_N - 1) + 5)
#define PF_MIXER_SIZE (2 + (1 + 2 + 3 + 4 + 5 + 6 + 7) * (PF_N - 1) + 7)
#endif

typedef struct pf6581_params
{
    /* The scalars and the small, hot tables first: the per-cycle code reaches them with
     * short offsets (the large tables are used through pointers set by the registers). */

    /* --- integrators --- */
    int32_t nVddt;                  /* Vdd - Vth with the chip's Vth offset (may be > 65535) */
    int32_t nVt;                    /* Vth with the offset */
    int32_t nVmin;
    int32_t snakeK;                 /* snake current factor (2^19 scale) */
    int32_t capHp, capBp;           /* 1/C relative to nominal, Q16, times rateDiv */
    int32_t rateDiv;                /* SID cycles per filter step (1 = every cycle) */
    int32_t vgMaxIndex;             /* the largest gate index the table covers */

    /* --- voices into the summer and the mixer ---
     * input = clamp((v * k + dc[env]) >> 27, 0, 65535), v the voice output in Q15 */
    int32_t voiceK, mixK;           /* Q12 */
    int32_t extFilt, extMix;        /* EXT IN (silent) routed to the summer / the mixer */

    /* --- input spread of the summer and the mixer --- */
    int32_t spreadVddt;             /* nominal Vddt, normalized */
    int32_t summerSpread, mixerSpread;  /* strength, Q12 (0 = off) */
    int32_t routeDC;                /* mixer units per voice routed into the filter */

    /* --- tables (16-bit normalized voltages, 0 = vmin, 65535 = vmax) --- */
    uint16_t opampRev[PF_N];        /* capacitor charge -> op-amp input (opamp_rev) */
    uint16_t vcrIds[PF_N];          /* VCR EKV current term (times uCox) */
    int32_t vcrVg[PF_VG_N];         /* VCR gate voltage by ((Vddt - Vw)^2 + Vgdt^2) / 2^17 */
    int32_t vcrVgHead[PF_VG_HEAD];  /* the same for indices below PF_VG_HEAD, every index */
    int64_t voiceDC[256];           /* Q27 */
    int64_t mixDC[256];             /* Q27 */
    uint16_t fcDac[2048];           /* cutoff DAC: FC -> Vw */
    uint16_t summer[PF_SUMMER_SIZE];
    uint16_t mixer[PF_MIXER_SIZE];
    uint16_t resonance[16][PF_N];
    uint16_t volume[16][PF_N];
} pf6581_params;

typedef struct pf6581_integrator
{
    int32_t vx, vc;
} pf6581_integrator;

typedef struct pf6581
{
    const pf6581_params *p;
    pf6581_integrator hp, bp;       /* hp turns Vhp into Vbp, bp Vbp into Vlp */
    int32_t Vhp, Vbp, Vlp;

    /* registers and what follows from them */
    uint16_t fc;
    uint64_t vwTerm;                /* (Vddt - Vw)^2 / 2 */
    const uint16_t *res;            /* resonance table */
    const uint16_t *vol;            /* volume table */
    const uint16_t *summer, *mixer; /* tables for the current input counts */
    uint8_t filt1, filt2, filt3, filtE, lp, bp_, hp_, voice3off;
    int nSum;                       /* summer inputs: the routed ones + 2 */
    int nMix;                       /* mixer inputs */
    int32_t mixRouteDC;             /* routeDC times the routed voices */
    uint32_t avgMul;                /* ceil(2^32 / rateDiv): the averaging without a division */

    /* pf6581_clock_sum's voice factors, by envelope: envDAC[env] * k / rateDiv
     * (pf6581_set_env_dac; init and reset leave them) */
    int32_t kVoiceE[256], kMixE[256];
} pf6581;

/* p must stay valid while the filter is used. Registers 0, the integrators at rest. */
void pf6581_init(pf6581 *f, const pf6581_params *p);

/* A write to a SID register ($15-$18 matter; others are ignored). */
void pf6581_write(pf6581 *f, int reg, uint8_t value);

/* The parameters changed (a new profile): redo what the registers derive from them. */
void pf6581_refresh(pf6581 *f);

/* One SID cycle. v: the voice outputs (waveform DAC x envelope DAC, Q15), env: the
 * envelope values. Returns the output, unsigned 16 bit (as residfp's Filter::clock). */
uint16_t pf6581_clock(pf6581 *f, const int32_t v[3], const uint8_t env[3]);

/* One filter step at a reduced rate (rateDiv SID cycles): vsum is the sum of the voice
 * outputs over those cycles (they are averaged, which cancels what would alias from the
 * step rate), env the envelopes of the last one. The caller holds the output in between.
 * With rateDiv 1 this is pf6581_clock. */
uint16_t pf6581_clock_avg(pf6581 *f, const int32_t vsum[3], const uint8_t env[3]);

/* The integer hand-off: wsum = the waveform DAC outputs in Q15 (round(oscDAC * 32768)),
 * summed over the rateDiv cycles, without the envelope; env = the envelopes in the last
 * cycle. The envelope is applied once here (pf6581_set_env_dac's factors), so the voices'
 * core only adds integers. Differs from pf6581_clock_avg by the rounding and when the
 * envelope steps inside a step. */
void pf6581_set_env_dac(pf6581 *f, const float envDAC[256]);
uint16_t pf6581_clock_sum(pf6581 *f, const int32_t wsum[3], const uint8_t env[3]);

/* The building blocks (exposed for the tests) */
uint32_t pf_isqrt64(uint64_t x);
int32_t pf_spread_index(const int32_t *in, int n, int32_t sum, int32_t strength, int32_t vddt);

#ifdef __cplusplus
}
#endif

#endif
