/*
 * picosid-grue: the SID's three voices (oscillators, noise, envelopes) in flat C99.
 *
 * A port of reSIDfp's WaveformGenerator and EnvelopeGenerator (libsidplayfp; Dag Lem,
 * Antti Lankila, Leandro Nini), cycle for cycle: everything the C64 can see is the same
 * (the accumulators, the noise register with the combined-waveform writeback, the
 * envelope counters with the ADSR delay bug, sync and ring modulation, OSC3 and ENV3).
 * Checked against residfp every cycle (firmware/host/pvcheck).
 *
 * The waveform tables (4 x 4096: 0xfff, triangle, sawtooth, saw & saw << 1) and the
 * combined-waveform pulldown tables (5 x 4096) come from the caller.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_PVOICE_H
#define PICOSID_PVOICE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PV_FAST
#define PV_FAST                     /* a section for the per-cycle code (the board bench) */
#endif

enum { PV_ATTACK, PV_DECAY_SUSTAIN, PV_RELEASE };

typedef struct pv_voice
{
    /* --- the waveform generator --- */
    uint32_t acc;                   /* 24-bit accumulator */
    uint32_t freq;
    uint32_t pw;                    /* 12 bits */
    uint32_t ringMsbMask;
    uint32_t noNoise, noiseOutput, noNoiseOrNoise;
    uint32_t noPulse, pulseOutput;
    uint32_t waveOut;               /* the 12-bit waveform output */
    uint32_t osc3;
    uint32_t triSawPipeline;        /* 8580 */
    uint32_t shiftRegister, shiftLatch;
    uint32_t shiftRegisterReset;    /* cycles until the test bit's reset/fade step */
    uint32_t floatingTtl;           /* cycles until the floating DAC fades a bit */
    const int16_t *wave;
    const int16_t *pulldown;        /* NULL: none */
    int32_t shiftPipeline;
    uint8_t waveform;               /* control >> 4 */
    uint8_t test, sync, testOrReset, msbRising, msbPulldown, strongPS;

    /* --- the envelope generator --- */
    uint16_t lfsr, rate;
    uint32_t expCounter, expPeriod, newExpPeriod;
    uint32_t statePipeline, envPipeline, expPipeline;
    uint8_t state, nextState, counterEnabled, gate, resetLfsr;
    uint8_t counter;                /* the envelope */
    uint8_t attack, decay, sustain, release;
    uint8_t env3;

    /* --- pv_clock3: how many more cycles each part may take the fast path (0: unknown) --- */
    uint32_t waveRun, envRun;
    /* a frozen envelope on the fast path without its rate matches (envSleep: valid while
     * pv_sid.lazyMask has this voice's bit): the cycle count and the LFSR when it started */
    uint32_t lazyAt;
    uint16_t lazyLfsr;
    /* a moving envelope asleep too (envStep, stepDir != 0): its counter steps by stepDir in
     * cycle stepAt, then every stepEvery cycles, stepsLeft more times; after a step the
     * LFSR is stepLfsr and the exponential counter 0 (lazyAt and lazyLfsr move there) */
    uint32_t stepAt, stepEvery;
    uint16_t stepsLeft;
    int8_t stepDir;
    uint8_t stepLfsr;

    /* --- the overload rule: the envelope as the exact code has it after a rate match's
     * batch, before envApproxKeep took the step at once (valid while pv_sid.shadowMask
     * has this voice's bit: until the next clock) --- */
    struct
    {
        uint32_t expCounter, expPeriod, statePipeline, envPipeline, expPipeline;
        uint16_t lfsr;
        uint8_t counter, counterEnabled, resetLfsr, nextState;
    } shadow;
    const struct pv_voice *ringSrc;     /* the voice ring modulation reads (pv_init) */
} pv_voice;

typedef struct pv_sid
{
    pv_voice v[3];
    int32_t nextVoiceSync;          /* cycles until the next hard sync check */
    uint8_t is6581;
    /* 1: core 0 is behind the bus; the envelopes take their counter steps without the
     * pipeline delays (envApprox3: not bit-exact, the LFSR and the rates stay exact) */
    uint8_t approx;
    uint8_t shadowMask;             /* a bit per voice: its shadow is valid (envApproxKeep) */
    uint8_t lazyMask;               /* a bit per voice: its envelope sleeps (envSleep) */
    uint32_t cycles;                /* cycles clocked (envSleep's clock; wraps) */
    const int16_t *waveTables;      /* [4][4096] */
    const int16_t *pulldownTables;  /* [5][4096] */
} pv_sid;

/* the constructor state of residfp's voices, then a reset */
void pv_init(pv_sid *s, int is6581, const int16_t *waveTables, const int16_t *pulldownTables);
/* other pulldown tables (a profile switch), the voices as they are; NULL: none for now
 * (combined waveforms play as plain ones until tables come again) */
void pv_set_pulldowns(pv_sid *s, const int16_t *pulldownTables);
/* A switch to the other chip model (a profile switch): its pulldowns, and what the model
 * decides at a control register write (the 6581's sawtooth MSB pulldown). The voices play
 * on; the rest follows at the next write or fade. */
void pv_set_model(pv_sid *s, int is6581, const int16_t *pulldownTables);
void pv_reset(pv_sid *s);
/* a register write: $00-$14 change the voices; every write re-arms the sync countdown */
void pv_write(pv_sid *s, int reg, uint8_t value);
/* one SID cycle: wave[i] the 12-bit waveform outputs, env[i] the envelopes */
void pv_clock(pv_sid *s, uint16_t wave[3], uint8_t env[3]);

/* three SID cycles: w[k][i] and e[k][i] for cycle k, voice i. The same as pv_clock three
 * times. Each voice's oscillator and envelope take a fast path when nothing rare can happen
 * in them; returns how many of the six did (0: the whole batch on the exact code). */
int pv_clock3(pv_sid *s, uint16_t w[3][3], uint8_t e[3][3]);
int pv_slow_reasons(const pv_sid *s);
void pv_clock_parts(pv_sid *s, uint16_t wave[3], uint8_t env[3], int parts);

static inline uint8_t pv_osc3(const pv_sid *s) { return (uint8_t)(s->v[2].osc3 >> 4); }
static inline uint8_t pv_env3(const pv_sid *s) { return s->v[2].env3; }

#ifdef __cplusplus
}
#endif

#endif
