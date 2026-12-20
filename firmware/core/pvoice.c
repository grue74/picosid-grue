/*
 * picosid-grue: the SID's three voices in flat C99. See pvoice.h.
 *
 * Ported from reSIDfp (libsidplayfp) WaveformGenerator and EnvelopeGenerator:
 * Copyright 2011-2025 Leandro Nini, 2007-2010 Antti Lankila, 2004 Dag Lem.
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include "pvoice.h"

#include <stddef.h>

#define PV_INLINE static inline __attribute__((always_inline))

#ifndef PV_SHIFT3
#define PV_SHIFT3 1     /* waveShift3 (0: the exact code, for timing the difference) */
#endif

#ifdef PV_TIMING
/* board timing (development): CPU cycles in pv_clock3's parts, from the DWT counter */
uint32_t pv_t_pre, pv_t_wave, pv_t_env;
#define PV_NOW() (*(volatile uint32_t *)0xE0001004u)
#endif

#ifdef PV_PROFILE
/* host profiling (pvcheck): per voice, pv_clock3 batches whose oscillator took the exact
 * code, whose envelope did, whose envelope took envFrozen3, and whose oscillator took
 * waveShift3 */
uint64_t pv_prof[3][4];
#define PV_PROF(voice, part) (pv_prof[voice][part]++)
#else
#define PV_PROF(voice, part) ((void)0)
#endif

/* the floating DAC and the test bit's shift register reset (residfp's warm-chip values) */
#define FLOATING_OUTPUT_TTL_6581R3   54000u
#define FLOATING_OUTPUT_FADE_6581R3  1400u
#define FLOATING_OUTPUT_TTL_8580R5   800000u
#define FLOATING_OUTPUT_FADE_8580R5  50000u
#define SHIFT_REGISTER_RESET_6581R3  50000u
#define SHIFT_REGISTER_FADE_6581R3   15000u
#define SHIFT_REGISTER_RESET_8580R5  986000u
#define SHIFT_REGISTER_FADE_8580R5   314300u

#define SHIFT_MASK (~((1u << 2) | (1u << 4) | (1u << 8) | (1u << 11) | (1u << 13) | \
                      (1u << 17) | (1u << 20) | (1u << 22)))

/* The rate counter is a 15-bit LFSR, clocked every cycle from 0x7fff until it matches the
 * rate's value. Its sequence has period 32767, so it is kept as its position in that
 * sequence (0 = 0x7fff), and each rate as the position of its value: the comparison is
 * the same, and the cycles to the next match are a subtraction. */
#define LFSR_PERIOD 32767u
#define RATE_NEVER  0xffffu         /* rate 0 (the power-up value): never matches */
static const uint16_t adsrtable[16] = {
    0x007f, 0x3000, 0x1e00, 0x0660, 0x0182, 0x5573, 0x000e, 0x3805,
    0x2424, 0x2220, 0x090c, 0x0ecd, 0x010e, 0x23f7, 0x5237, 0x64a8
};
static uint16_t ratePos[16];        /* the positions of adsrtable's values (pv_init) */

static void initRatePos(void)
{
    uint32_t l = 0x7fff;
    for (uint32_t i = 0; i < LFSR_PERIOD; i++)
    {
        for (int k = 0; k < 16; k++)
            if (adsrtable[k] == l)
                ratePos[k] = (uint16_t)i;
        const uint32_t fb = ((l << 14) ^ (l << 13)) & 0x4000;
        l = (l >> 1) | fb;
    }
}

/* ---------------------------------------------------------------- waveform: helpers */

PV_INLINE void setNoNoiseOrNoise(pv_voice *v)
{
    v->noNoiseOrNoise = v->noNoise | v->noiseOutput;
}

PV_INLINE void setNoiseOutput(pv_voice *v)
{
    const uint32_t r = v->shiftRegister;
    v->noiseOutput =
        ((r & (1u <<  2)) <<  9) |
        ((r & (1u <<  4)) <<  6) |
        ((r & (1u <<  8)) <<  1) |
        ((r & (1u << 11)) >>  3) |
        ((r & (1u << 13)) >>  6) |
        ((r & (1u << 17)) >> 11) |
        ((r & (1u << 20)) >> 15) |
        ((r & (1u << 22)) >> 18);
    setNoNoiseOrNoise(v);
}

PV_INLINE uint32_t noiseWriteback(uint32_t o)
{
    return
        ((o & (1u << 11)) >>  9) |
        ((o & (1u << 10)) >>  6) |
        ((o & (1u <<  9)) >>  1) |
        ((o & (1u <<  8)) <<  3) |
        ((o & (1u <<  7)) <<  6) |
        ((o & (1u <<  6)) << 11) |
        ((o & (1u <<  5)) << 15) |
        ((o & (1u <<  4)) << 18);
}

static int doWriteback(uint8_t wOld, uint8_t wNew, int is6581)
{
    if (wOld <= 8)
        return 0;
    if (wNew < 8)
        return 0;
    if (wNew == 8 && wOld != 0xf)
        return 0;
    if (is6581 &&
        ((((wOld & 0x3) == 0x1) && ((wNew & 0x3) == 0x2))
         || (((wOld & 0x3) == 0x2) && ((wNew & 0x3) == 0x1))))
        return 0;
    if (wOld == 0xc)
        return 0;
    if (wNew == 0xc)
        return 0;
    return 1;
}

static void shiftPhase2(pv_voice *v, uint8_t wOld, uint8_t wNew, int is6581)
{
    if (doWriteback(wOld, wNew, is6581))
        v->shiftLatch = (v->shiftRegister & SHIFT_MASK) | noiseWriteback(v->waveOut);
    const uint32_t bit22 = ((v->testOrReset ? 1u : 0u) | v->shiftLatch) << 22;
    const uint32_t bit0 = (bit22 ^ (v->shiftLatch << 17)) & (1u << 22);
    v->shiftRegister = (v->shiftLatch >> 1) | bit0;
    setNoiseOutput(v);
}

static void writeShiftRegister(pv_voice *v)
{
    if (v->shiftPipeline != 1 && !v->test)
    {
        v->shiftRegister = v->shiftRegister & (SHIFT_MASK | noiseWriteback(v->waveOut));
        v->noiseOutput &= v->waveOut;
    }
    else
        v->noiseOutput = v->waveOut;
    setNoNoiseOrNoise(v);
}

static void shiftregBitfade(pv_voice *v, int is6581)
{
    v->shiftRegister |= v->shiftRegister >> 1;
    v->shiftRegister |= 0x400000;
    if (v->shiftRegister != 0x7fffff)
        v->shiftRegisterReset = is6581 ? SHIFT_REGISTER_FADE_6581R3 : SHIFT_REGISTER_FADE_8580R5;
}

static void waveBitfade(pv_voice *v, int is6581)
{
    v->waveOut &= v->waveOut >> 1;
    v->osc3 = v->waveOut;
    if (v->waveOut != 0)
        v->floatingTtl = is6581 ? FLOATING_OUTPUT_FADE_6581R3 : FLOATING_OUTPUT_FADE_8580R5;
}

static void setPulldown(pv_sid *s, pv_voice *v)
{
    const int16_t *t = s->pulldownTables;
    if (t == NULL)
    {
        v->pulldown = NULL;     /* no tables (a profile build has them): plain waveforms */
        return;
    }
    switch (v->waveform & 0x7)
    {
    case 3: v->pulldown = t + 0 * 4096; break;
    case 4: v->pulldown = (v->waveform & 0x8) ? t + 4 * 4096 : NULL; break;
    case 5: v->pulldown = t + 1 * 4096; break;
    case 6: v->pulldown = t + 2 * 4096; break;
    case 7: v->pulldown = t + 3 * 4096; break;
    default: v->pulldown = NULL;
    }
}

/* ---------------------------------------------------------------- waveform: per cycle */

PV_INLINE void waveClock(pv_voice *v, int is6581)
{
    if (v->test)
    {
        if (v->shiftRegisterReset != 0 && --v->shiftRegisterReset == 0)
        {
            shiftregBitfade(v, is6581);
            v->shiftLatch = v->shiftRegister;
            setNoiseOutput(v);
        }
        v->testOrReset = 1;
        v->pulseOutput = 0xfff;
    }
    else
    {
        const uint32_t old = v->acc;
        v->acc = (v->acc + v->freq) & 0xffffff;
        const uint32_t set = ~old & v->acc;
        v->msbRising = (set & 0x800000) != 0;
        if (set & 0x080000)
            v->shiftPipeline = 2;
        else if (v->shiftPipeline != 0)
        {
            switch (--v->shiftPipeline)
            {
            case 0:
                shiftPhase2(v, v->waveform, v->waveform, is6581);
                break;
            case 1:
                v->testOrReset = 0;
                v->shiftLatch = v->shiftRegister;
                break;
            }
        }
    }
}

PV_INLINE uint32_t waveOutput(pv_voice *v, uint32_t prevAcc, int is6581)
{
    if (v->waveform != 0)
    {
        const uint32_t ix = (v->acc ^ (~prevAcc & v->ringMsbMask)) >> 12;
        v->waveOut = (uint32_t)v->wave[ix] & (v->noPulse | v->pulseOutput) & v->noNoiseOrNoise;
        if (v->pulldown != NULL)
            v->waveOut = (uint32_t)v->pulldown[v->waveOut];

        if (!is6581 && (v->waveform & 3))
        {
            v->osc3 = v->triSawPipeline & (v->noPulse | v->pulseOutput) & v->noNoiseOrNoise;
            if (v->pulldown != NULL)
                v->osc3 = (uint32_t)v->pulldown[v->osc3];
            v->triSawPipeline = (uint32_t)v->wave[ix];
        }
        else
            v->osc3 = v->waveOut;

        if (v->msbPulldown && (v->waveOut & 0x800) == 0)
        {
            v->msbRising = 0;
            v->acc &= 0x7fffff;
        }

        if (v->waveform > 0x8)
            writeShiftRegister(v);
    }
    else
    {
        if (v->floatingTtl != 0 && --v->floatingTtl == 0)
            waveBitfade(v, is6581);
    }
    v->pulseOutput = ((v->acc >> 12) >= v->pw) ? 0xfff : 0x000;
    return v->waveOut;
}

/* ---------------------------------------------------------------- envelope */

PV_INLINE void stateChange(pv_voice *v)
{
    v->statePipeline--;
    switch (v->nextState)
    {
    case PV_ATTACK:
        if (v->statePipeline == 1)
            v->rate = ratePos[v->decay];
        else if (v->statePipeline == 0)
        {
            v->state = PV_ATTACK;
            v->rate = ratePos[v->attack];
            v->counterEnabled = 1;
        }
        break;
    case PV_DECAY_SUSTAIN:
        if (v->statePipeline == 0)
        {
            v->state = PV_DECAY_SUSTAIN;
            v->rate = ratePos[v->decay];
        }
        break;
    case PV_RELEASE:
        if ((v->state == PV_ATTACK && v->statePipeline == 0)
            || (v->state == PV_DECAY_SUSTAIN && v->statePipeline == 1))
        {
            v->state = PV_RELEASE;
            v->rate = ratePos[v->release];
        }
        break;
    }
}

PV_INLINE void setExpCounter(pv_voice *v)
{
    switch (v->counter)
    {
    case 0xff:
    case 0x00: v->newExpPeriod = 1; break;
    case 0x5d: v->newExpPeriod = 2; break;
    case 0x36: v->newExpPeriod = 4; break;
    case 0x1a: v->newExpPeriod = 8; break;
    case 0x0e: v->newExpPeriod = 16; break;
    case 0x06: v->newExpPeriod = 30; break;
    }
}

PV_INLINE void envClock(pv_voice *v)
{
    v->env3 = v->counter;

    if (v->newExpPeriod > 0)
    {
        v->expPeriod = v->newExpPeriod;
        v->newExpPeriod = 0;
    }

    if (v->statePipeline)
        stateChange(v);

    if (v->envPipeline != 0 && --v->envPipeline == 0)
    {
        if (v->counterEnabled)
        {
            if (v->state == PV_ATTACK)
            {
                if (++v->counter == 0xff)
                {
                    v->nextState = PV_DECAY_SUSTAIN;
                    v->statePipeline = 3;
                }
            }
            else if (v->state == PV_DECAY_SUSTAIN || v->state == PV_RELEASE)
            {
                if (--v->counter == 0x00)
                    v->counterEnabled = 0;
            }
            setExpCounter(v);
        }
    }
    else if (v->expPipeline != 0 && --v->expPipeline == 0)
    {
        v->expCounter = 0;
        if ((v->state == PV_DECAY_SUSTAIN && v->counter != v->sustain) || v->state == PV_RELEASE)
            v->envPipeline = 1;
    }
    else if (v->resetLfsr)
    {
        v->lfsr = 0;                /* 0x7fff */
        v->resetLfsr = 0;
        if (v->state == PV_ATTACK)
        {
            v->expCounter = 0;
            v->envPipeline = 2;
        }
        else
        {
            if (v->counterEnabled && ++v->expCounter == v->expPeriod)
                v->expPipeline = v->expPeriod != 1 ? 2 : 1;
        }
    }

    if (v->lfsr != v->rate)
        v->lfsr = (uint16_t)(v->lfsr + 1 == LFSR_PERIOD ? 0 : v->lfsr + 1);
    else
        v->resetLfsr = 1;
}

/* ---------------------------------------------------------------- writes, sync, reset */

static void voiceSync(pv_sid *s, int sync)
{
    if (sync)
    {
        for (int i = 0; i < 3; i++)
        {
            const pv_voice *v = &s->v[i];
            const pv_voice *prev = &s->v[(i + 2) % 3];
            pv_voice *next = &s->v[(i + 1) % 3];
            if (v->msbRising && next->sync && !(v->sync && prev->msbRising))
                next->acc = 0;
        }
    }
    s->nextVoiceSync = 0x7fffffff;
    for (int i = 0; i < 3; i++)
    {
        const pv_voice *v = &s->v[i];
        if (v->test || v->freq == 0 || !s->v[(i + 1) % 3].sync)
            continue;
        const uint32_t t = ((0x7fffff - v->acc) & 0xffffff) / v->freq + 1;
        if (t < (uint32_t)s->nextVoiceSync)
            s->nextVoiceSync = (int32_t)t;
    }
}

static void writeControl(pv_sid *s, pv_voice *v, uint8_t control)
{
    const int is6581 = s->is6581;

    /* the waveform generator */
    const uint8_t wPrev = v->waveform;
    const uint8_t testPrev = v->test;
    v->waveform = (control >> 4) & 0x0f;
    v->test = (control & 0x08) != 0;
    v->sync = (control & 0x02) != 0;
    v->ringMsbMask = ((~(uint32_t)control >> 5) & ((uint32_t)control >> 2) & 0x1) << 23;

    if (v->waveform != wPrev)
    {
        v->wave = s->waveTables + (v->waveform & 0x3) * 4096;
        setPulldown(s, v);
        v->noNoise = (v->waveform & 0x8) != 0 ? 0x000 : 0xfff;
        setNoNoiseOrNoise(v);
        v->noPulse = (v->waveform & 0x4) != 0 ? 0x000 : 0xfff;
        if (v->waveform == 0)
            v->floatingTtl = is6581 ? FLOATING_OUTPUT_TTL_6581R3 : FLOATING_OUTPUT_TTL_8580R5;
        v->msbPulldown = is6581 && (v->waveform & 2) && !(v->strongPS && v->waveform == 6);
    }

    if (v->test != testPrev)
    {
        if (v->test)
        {
            v->acc = 0;
            v->shiftPipeline = 0;
            v->shiftLatch = v->shiftRegister;
            v->shiftRegisterReset = is6581 ? SHIFT_REGISTER_RESET_6581R3 : SHIFT_REGISTER_RESET_8580R5;
        }
        else
            shiftPhase2(v, wPrev, v->waveform, is6581);
    }

    /* the envelope generator */
    const uint8_t gateNext = (control & 0x01) != 0;
    if (gateNext != v->gate)
    {
        v->gate = gateNext;
        if (gateNext)
        {
            v->nextState = PV_ATTACK;
            v->statePipeline = 2;
            if (v->resetLfsr || v->expPipeline == 2)
                v->envPipeline = (v->expPeriod == 1) || (v->expPipeline == 2) ? 2 : 4;
            else if (v->expPipeline == 1)
                v->statePipeline = 3;
        }
        else
        {
            v->nextState = PV_RELEASE;
            v->statePipeline = v->envPipeline > 0 ? 3 : 2;
        }
    }
}

void pv_write(pv_sid *s, int reg, uint8_t value)
{
    if (reg < 0 || reg > 0x14)
    {
        voiceSync(s, 0);        /* as SidCore::write: after every register */
        return;
    }
    pv_voice *v = &s->v[reg / 7];
    v->waveRun = v->envRun = 0;     /* pv_clock3's runs: unknown */
    switch (reg % 7)
    {
    case 0: v->freq = (v->freq & 0xff00) | value; break;
    case 1: v->freq = ((uint32_t)value << 8 & 0xff00) | (v->freq & 0xff); break;
    case 2: v->pw = (v->pw & 0xf00) | value; break;
    case 3: v->pw = ((uint32_t)value << 8 & 0xf00) | (v->pw & 0x0ff); break;
    case 4: writeControl(s, v, value); break;
    case 5:
        v->attack = (value >> 4) & 0x0f;
        v->decay = value & 0x0f;
        if (v->state == PV_ATTACK)
            v->rate = ratePos[v->attack];
        else if (v->state == PV_DECAY_SUSTAIN)
            v->rate = ratePos[v->decay];
        break;
    case 6:
        v->sustain = (value & 0xf0) | ((value >> 4) & 0x0f);
        v->release = value & 0x0f;
        if (v->state == PV_RELEASE)
            v->rate = ratePos[v->release];
        break;
    }
    voiceSync(s, 0);
}

void pv_reset(pv_sid *s)
{
    for (int i = 0; i < 3; i++)
    {
        pv_voice *v = &s->v[i];

        /* waveform (the accumulator is not changed on reset) */
        v->freq = 0;
        v->pw = 0;
        v->msbRising = 0;
        v->waveform = 0;
        v->osc3 = 0;
        v->test = 0;
        v->sync = 0;
        v->strongPS = 0;
        v->msbPulldown = 0;
        v->wave = s->waveTables;
        v->pulldown = NULL;
        v->ringMsbMask = 0;
        v->noNoise = 0xfff;
        v->noPulse = 0xfff;
        v->pulseOutput = 0xfff;
        v->shiftRegisterReset = 0;
        v->shiftRegister = 0x7fffff;
        v->testOrReset = 1;
        v->shiftLatch = v->shiftRegister;
        shiftPhase2(v, 0, 0, s->is6581);
        v->shiftPipeline = 0;
        v->waveOut = 0;
        v->floatingTtl = 0;

        /* envelope (the counter is not changed on reset) */
        v->envPipeline = 0;
        v->statePipeline = 0;
        v->attack = v->decay = v->sustain = v->release = 0;
        v->gate = 0;
        v->resetLfsr = 1;
        v->expCounter = 0;
        v->expPeriod = 1;
        v->newExpPeriod = 0;
        v->state = PV_RELEASE;
        v->counterEnabled = 1;
        v->rate = ratePos[v->release];
    }
    voiceSync(s, 0);
}

void pv_set_pulldowns(pv_sid *s, const int16_t *pulldownTables)
{
    /* each voice's table from its waveform again (NULL tables: none, until new ones come) */
    s->pulldownTables = pulldownTables;
    for (int i = 0; i < 3; i++)
        setPulldown(s, &s->v[i]);
}

void pv_set_model(pv_sid *s, int is6581, const int16_t *pulldownTables)
{
    pv_set_pulldowns(s, pulldownTables);
    s->is6581 = (uint8_t)(is6581 != 0);
    for (int i = 0; i < 3; i++)
    {
        pv_voice *v = &s->v[i];
        v->msbPulldown = s->is6581 && (v->waveform & 2) && !(v->strongPS && v->waveform == 6);
        v->waveRun = 0;
    }
}

void pv_init(pv_sid *s, int is6581, const int16_t *waveTables, const int16_t *pulldownTables)
{
    if (ratePos[1] == 0)
        initRatePos();
    s->is6581 = (uint8_t)(is6581 != 0);
    s->waveTables = waveTables;
    s->pulldownTables = pulldownTables;
    for (int i = 0; i < 3; i++)
    {
        pv_voice *v = &s->v[i];
        /* residfp's member initializers */
        v->wave = NULL;
        v->pulldown = NULL;
        v->pw = 0;
        v->shiftRegister = 0;
        v->shiftLatch = 0;
        v->shiftPipeline = 0;
        v->ringMsbMask = 0;
        v->noNoise = 0;
        v->noiseOutput = 0;
        v->noNoiseOrNoise = 0;
        v->noPulse = 0;
        v->pulseOutput = 0;
        v->waveOut = 0;
        v->acc = 0x555555;
        v->freq = 0;
        v->triSawPipeline = 0x555;
        v->osc3 = 0;
        v->shiftRegisterReset = 0;
        v->floatingTtl = 0;
        v->waveform = 0;
        v->test = v->sync = 0;
        v->testOrReset = 0;
        v->msbRising = 0;
        v->strongPS = 0;
        v->msbPulldown = 0;

        v->lfsr = 0;                /* 0x7fff */
        v->rate = RATE_NEVER;       /* 0 */
        v->expCounter = 0;
        v->expPeriod = 1;
        v->newExpPeriod = 0;
        v->statePipeline = 0;
        v->envPipeline = 0;
        v->expPipeline = 0;
        v->state = PV_RELEASE;
        v->nextState = PV_RELEASE;
        v->counterEnabled = 1;
        v->gate = 0;
        v->resetLfsr = 0;
        v->counter = 0xaa;
        v->attack = v->decay = v->sustain = v->release = 0;
        v->env3 = 0;
        v->waveRun = v->envRun = 0;
    }
    s->nextVoiceSync = 0;
    pv_reset(s);
}

/* ---------------------------------------------------------------- 3 cycles at once
 *
 * Per voice, the oscillator and the envelope are independent, and the voices depend on each
 * other only through ring modulation (the previous voice's accumulator) and hard sync. So
 * for 3 cycles each voice's oscillator, and each envelope, takes a fast path with its state
 * in registers when nothing rare can happen in them, else the exact per-cycle code. */

/* Noise combined with another waveform, locked up: the shift register and the noise output
 * are 0 (the writeback has cleared them) and the test bit is off. Then each cycle's
 * writeback keeps them 0 and the output is the pulldown of 0: the fast path's general
 * branch computes the same, without the writeback. A shift (bit 19) still ends the run. */
PV_INLINE int noiseLocked(const pv_voice *v)
{
    return !v->test && (v->shiftRegister | v->noiseOutput) == 0;
}

/* For how many cycles from now may the oscillator take the fast path? Until a noise shift
 * starts (accumulator bit 19 rising), the floating DAC fades, or the test bit's shift
 * register reset; never with a shift pending, nor with noise combined with another
 * waveform unless it is locked up (noiseLocked). */
#define RUN_FOREVER 0x7fffffffu
static uint32_t waveRunFrom(const pv_voice *v)
{
    if (v->shiftPipeline || (v->waveform > 8 && !noiseLocked(v)))
        return 0;
    uint32_t run = RUN_FOREVER;
    if (v->waveform == 0 && v->floatingTtl != 0 && v->floatingTtl - 1 < run)
        run = v->floatingTtl - 1;               /* the fade comes in cycle ttl */
    if (v->test)
    {
        if (v->shiftRegisterReset != 0 && v->shiftRegisterReset - 1 < run)
            run = v->shiftRegisterReset - 1;
    }
    else if (v->freq != 0)
    {
        /* bit 19 rises when the low 20 bits pass 0x80000 from below (freq < 0x80000) */
        const uint32_t x = v->acc & 0xfffff;
        const uint32_t to = (x < 0x80000 ? 0x80000u : 0x180000u) - x;
        const uint32_t c = (to + v->freq - 1) / v->freq;    /* the rise is in cycle c */
        if (c - 1 < run)
            run = c - 1;
    }
    return run;
}

/* For how many cycles from now may the envelope take the fast path? Until its LFSR
 * matches the rate (an envelope step); never with a pipeline active. */
static uint32_t envRunFrom(const pv_voice *v)
{
    if (v->newExpPeriod | v->statePipeline | v->envPipeline | v->expPipeline | v->resetLfsr)
        return 0;
    if (v->rate == RATE_NEVER)
        return RUN_FOREVER;
    return v->rate >= v->lfsr ? (uint32_t)v->rate - v->lfsr
                              : (uint32_t)v->rate + LFSR_PERIOD - v->lfsr;
}

/* One oscillator's 3 cycles on the fast path. prevAcc: the accumulator the ring
 * modulation reads in each cycle; accOut: this voice's after its output. */
PV_INLINE void waveFast3(pv_voice *v, const uint32_t prevAcc[3], uint32_t accOut[3],
                         uint16_t w[3][3], int col, int is6581)
{
    uint32_t acc = v->acc;
    const uint32_t pw = v->pw;
    uint32_t pulse = v->pulseOutput;
    const int test = v->test;
    /* the 8580's tri/saw reach OSC3 a cycle late (waveOutput's triSawPipeline) */
    const int pipe8580 = !is6581 && (v->waveform & 3);

    if (v->waveform != 0 && !test && v->pulldown == NULL
        && !(v->msbPulldown && v->waveform != 2))
    {
        /* the common case: one plain waveform (or noise), no pulldown, no test bit. The
         * output mask is (noPulse | pulse) & noNoiseOrNoise, pulse 0 or 0xfff. */
        const uint32_t freq = v->freq;
        const int16_t *wave = v->wave;
        const uint32_t ring = v->ringMsbMask;
        const uint32_t maskHi = v->noNoiseOrNoise;
        const uint32_t maskLo = v->noPulse & v->noNoiseOrNoise;
        uint32_t old = acc, out = 0;
        uint32_t tab = 0, prevTab = v->triSawPipeline, mask = 0;
        for (int k = 0; k < 3; k++)
        {
            old = acc;
            acc = (acc + freq) & 0xffffff;
            const uint32_t ix = (acc ^ (~prevAcc[k] & ring)) >> 12;
            prevTab = tab;
            tab = (uint32_t)wave[ix];
            mask = pulse ? maskHi : maskLo;
            out = tab & mask;
            pulse = ((acc >> 12) >= pw) ? 0xfff : 0x000;
            w[k][col] = (uint16_t)out;
            accOut[k] = acc;
        }
        v->acc = acc;
        v->pulseOutput = pulse;
        v->waveOut = out;
        if (pipe8580)
        {
            /* OSC3 is the second cycle's table value under the third cycle's mask */
            v->osc3 = prevTab & mask;
            v->triSawPipeline = tab;
        }
        else
            v->osc3 = out;
        /* the plain sawtooth's MSB pulldown changes nothing: its output bit 11 is bit 23 */
        v->msbRising = (uint8_t)(((~old & acc) >> 23) & 1);
        return;
    }

    if (v->waveform != 0 && !test && !v->msbPulldown)
    {
        /* a combined waveform (a pulldown, no test bit, no MSB pulldown): as above, the
         * output through the pulldown. Only the batch's last OSC3 is kept, so the 8580's
         * late tri/saw goes through the pulldown once, not every cycle (Fortress of Narzod
         * holds voice 3 on pulse+triangle for 20 s: core 0 ran out of time there). */
        const uint32_t freq = v->freq;
        const int16_t *wave = v->wave;
        const int16_t *pulldown = v->pulldown;
        const uint32_t ring = v->ringMsbMask;
        const uint32_t maskHi = v->noNoiseOrNoise;
        const uint32_t maskLo = v->noPulse & v->noNoiseOrNoise;
        uint32_t old = acc, out = 0;
        uint32_t tab = 0, prevTab = v->triSawPipeline, mask = 0;
        for (int k = 0; k < 3; k++)
        {
            old = acc;
            acc = (acc + freq) & 0xffffff;
            const uint32_t ix = (acc ^ (~prevAcc[k] & ring)) >> 12;
            prevTab = tab;
            tab = (uint32_t)wave[ix];
            mask = pulse ? maskHi : maskLo;
            out = (uint32_t)pulldown[tab & mask];
            pulse = ((acc >> 12) >= pw) ? 0xfff : 0x000;
            w[k][col] = (uint16_t)out;
            accOut[k] = acc;
        }
        v->acc = acc;
        v->pulseOutput = pulse;
        v->waveOut = out;
        if (pipe8580)
        {
            v->osc3 = (uint32_t)pulldown[prevTab & mask];
            v->triSawPipeline = tab;
        }
        else
            v->osc3 = out;
        v->msbRising = (uint8_t)(((~old & acc) >> 23) & 1);
        return;
    }

    const uint32_t freq = test ? 0 : v->freq;       /* the test bit holds the accumulator */
    uint32_t out = v->waveOut;
    uint32_t osc3 = v->osc3;
    uint32_t msbRising = v->msbRising;
    if (v->waveform != 0)
    {
        const int16_t *wave = v->wave;
        const int16_t *pulldown = v->pulldown;
        const uint32_t noPulse = v->noPulse;
        const uint32_t nnno = v->noNoiseOrNoise;
        const uint32_t ring = v->ringMsbMask;
        const uint32_t msbPulldown = v->msbPulldown;
        uint32_t triSaw = v->triSawPipeline;
        for (int k = 0; k < 3; k++)
        {
            if (test)
                pulse = 0xfff;
            else
            {
                const uint32_t old = acc;
                acc = (acc + freq) & 0xffffff;
                msbRising = ((~old & acc) >> 23) & 1;
            }
            const uint32_t ix = (acc ^ (~prevAcc[k] & ring)) >> 12;
            const uint32_t mask = (noPulse | pulse) & nnno;
            out = (uint32_t)wave[ix] & mask;
            if (pulldown != NULL)
                out = (uint32_t)pulldown[out];
            if (pipe8580)
            {
                osc3 = triSaw & mask;
                if (pulldown != NULL)
                    osc3 = (uint32_t)pulldown[osc3];
                triSaw = (uint32_t)wave[ix];
            }
            else
                osc3 = out;
            if (msbPulldown && (out & 0x800) == 0)
            {
                msbRising = 0;
                acc &= 0x7fffff;
            }
            pulse = ((acc >> 12) >= pw) ? 0xfff : 0x000;
            w[k][col] = (uint16_t)out;
            accOut[k] = acc;
        }
        v->triSawPipeline = triSaw;
    }
    else
    {
        for (int k = 0; k < 3; k++)
        {
            if (!test)
            {
                const uint32_t old = acc;
                acc = (acc + freq) & 0xffffff;
                msbRising = ((~old & acc) >> 23) & 1;
            }
            pulse = ((acc >> 12) >= pw) ? 0xfff : 0x000;
            w[k][col] = (uint16_t)out;
            accOut[k] = acc;
        }
        if (v->floatingTtl != 0)
            v->floatingTtl -= 3;
    }
    if (test)
    {
        v->testOrReset = 1;
        if (v->shiftRegisterReset != 0)
            v->shiftRegisterReset -= 3;
    }
    v->acc = acc;
    v->pulseOutput = pulse;
    v->waveOut = out;
    v->osc3 = osc3;
    v->msbRising = (uint8_t)msbRising;
}

/* One oscillator's 3 cycles on the exact code */
static void waveExact3(pv_voice *v, const uint32_t prevAcc[3], uint32_t accOut[3],
                       uint16_t w[3][3], int col, int is6581)
{
    for (int k = 0; k < 3; k++)
    {
        waveClock(v, is6581);
        w[k][col] = (uint16_t)waveOutput(v, prevAcc[k], is6581);
        accOut[k] = v->acc;
    }
}

/* One oscillator's 3 cycles with a noise shift starting or under way (accumulator bit 19
 * rising, or shiftPipeline set), when nothing else rare can happen: no test bit, no noise
 * combined with another waveform (so no writeback: shiftPhase2 with the same waveform
 * before and after), no floating-DAC fade in these cycles (shiftOk). waveClock and
 * waveOutput per cycle, the state in registers; the shift register and the noise mask as
 * the exact code has them. La Mer: high notes on voices 1 and 2 shift every 16-64 cycles,
 * and each shift sent the voice to waveExact3 for two batches. */
static int shiftOk(const pv_voice *v)
{
    return !v->test && v->waveform <= 8
        && !(v->waveform == 0 && v->floatingTtl != 0 && v->floatingTtl - 1 < 3);
}

static void waveShift3(pv_voice *v, const uint32_t prevAcc[3], uint32_t accOut[3],
                       uint16_t w[3][3], int col, int is6581)
{
    const uint8_t wf = v->waveform;
    const uint32_t freq = v->freq;
    const uint32_t pw = v->pw;
    uint32_t acc = v->acc;
    uint32_t pulse = v->pulseOutput;
    uint32_t out = v->waveOut, osc3 = v->osc3;
    uint32_t msbRising = v->msbRising;
    int32_t pipe = v->shiftPipeline;
    for (int k = 0; k < 3; k++)
    {
        /* waveClock, no test bit */
        const uint32_t old = acc;
        acc = (acc + freq) & 0xffffff;
        const uint32_t set = ~old & acc;
        msbRising = (set >> 23) & 1;
        if (set & 0x080000)
            pipe = 2;
        else if (pipe != 0)
        {
            if (--pipe == 1)
            {
                v->testOrReset = 0;
                v->shiftLatch = v->shiftRegister;
            }
            else
                shiftPhase2(v, wf, wf, is6581);     /* the noise mask too */
        }
        /* waveOutput: no writeback (waveform <= 8), no fade in these cycles */
        if (wf != 0)
        {
            const uint32_t ix = (acc ^ (~prevAcc[k] & v->ringMsbMask)) >> 12;
            const uint32_t mask = (v->noPulse | pulse) & v->noNoiseOrNoise;
            const uint32_t tab = (uint32_t)v->wave[ix];
            out = tab & mask;
            if (v->pulldown != NULL)
                out = (uint32_t)v->pulldown[out];
            if (!is6581 && (wf & 3))
            {
                osc3 = v->triSawPipeline & mask;
                if (v->pulldown != NULL)
                    osc3 = (uint32_t)v->pulldown[osc3];
                v->triSawPipeline = tab;
            }
            else
                osc3 = out;
            if (v->msbPulldown && (out & 0x800) == 0)
            {
                msbRising = 0;
                acc &= 0x7fffff;
            }
        }
        pulse = ((acc >> 12) >= pw) ? 0xfff : 0x000;
        w[k][col] = (uint16_t)out;
        accOut[k] = acc;
    }
    if (wf == 0 && v->floatingTtl != 0)
        v->floatingTtl -= 3;
    v->acc = acc;
    v->pulseOutput = pulse;
    v->waveOut = out;
    v->osc3 = osc3;
    v->msbRising = (uint8_t)msbRising;
    v->shiftPipeline = pipe;
}

static void envExact3(pv_voice *v, uint8_t e[3][3], int col)
{
    for (int k = 0; k < 3; k++)
    {
        envClock(v);
        e[k][col] = v->counter;
    }
}

PV_INLINE void envFast3(pv_voice *v, uint8_t e[3][3], int col)
{
    const uint8_t c = v->counter;
    v->env3 = c;
    e[0][col] = e[1][col] = e[2][col] = c;
    const uint32_t l = (uint32_t)v->lfsr + 3;
    v->lfsr = (uint16_t)(l >= LFSR_PERIOD ? l - LFSR_PERIOD : l);
}

/* one oscillator's 3 cycles: fast if it may, else exact (and its run is unknown again) */
PV_INLINE int wave3(pv_voice *v, const uint32_t prevAcc[3], uint32_t accOut[3],
                    uint16_t w[3][3], int col, int is6581)
{
    if (v->waveRun < 3)
        v->waveRun = waveRunFrom(v);
    if (v->waveRun >= 3)
    {
        waveFast3(v, prevAcc, accOut, w, col, is6581);
        if (v->waveRun != RUN_FOREVER)
            v->waveRun -= 3;
        return 1;
    }
    v->waveRun = 0;
    if (PV_SHIFT3 && shiftOk(v))
    {
        waveShift3(v, prevAcc, accOut, w, col, is6581);
        PV_PROF(col, 2 + 1);
        return 1;
    }
    waveExact3(v, prevAcc, accOut, w, col, is6581);
    PV_PROF(col, 0);
    return 0;
}

/* A frozen envelope: its counter can't change (release at 0, or decay/sustain at the
 * sustain level) and no pipeline that could step it runs. A rate match (every 9 cycles at
 * rate 0, common in tunes) then only resets the LFSR and, with the counter enabled, steps
 * the exponential counter, whose pipeline resets it without a counter step. envClock does
 * exactly that, more slowly; this is it without the branches that can't happen. */
PV_INLINE int envFrozen(const pv_voice *v)
{
    if (v->newExpPeriod | v->statePipeline | v->envPipeline)
        return 0;
    if (v->state == PV_RELEASE)
        return !v->counterEnabled && v->expPipeline == 0;
    return v->state == PV_DECAY_SUSTAIN && v->counter == v->sustain;
}

PV_INLINE void envFrozen3(pv_voice *v, uint8_t e[3][3], int col)
{
    const uint8_t c = v->counter;
    v->env3 = c;
    e[0][col] = e[1][col] = e[2][col] = c;
    /* the state in registers (Doped Cows: a quarter of all envelope batches come here) */
    uint32_t lfsr = v->lfsr;
    const uint32_t rate = v->rate;
    uint32_t expPipeline = v->expPipeline, expCounter = v->expCounter;
    uint32_t resetLfsr = v->resetLfsr;
    const uint32_t expPeriod = v->expPeriod;
    const uint32_t enabled = v->counterEnabled;
    for (int k = 0; k < 3; k++)
    {
        /* as envClock, with envPipeline 0 and the counter unable to change */
        if (expPipeline != 0 && --expPipeline == 0)
            expCounter = 0;
        else if (resetLfsr)
        {
            lfsr = 0;
            resetLfsr = 0;
            if (enabled && ++expCounter == expPeriod)
                expPipeline = expPeriod != 1 ? 2 : 1;
        }
        if (lfsr != rate)
            lfsr = lfsr + 1 == LFSR_PERIOD ? 0 : lfsr + 1;
        else
            resetLfsr = 1;
    }
    v->lfsr = (uint16_t)lfsr;
    v->expPipeline = expPipeline;
    v->expCounter = expCounter;
    v->resetLfsr = (uint8_t)resetLfsr;
}

PV_INLINE int env3(pv_voice *v, uint8_t e[3][3], int col)
{
    if (v->envRun < 3)
        v->envRun = envRunFrom(v);
    if (v->envRun >= 3)
    {
        envFast3(v, e, col);
        if (v->envRun != RUN_FOREVER)
            v->envRun -= 3;
        return 1;
    }
    if (envFrozen(v))
    {
        envFrozen3(v, e, col);
        v->envRun = 0;
        PV_PROF(col, 2);
        return 1;
    }
    envExact3(v, e, col);
    v->envRun = 0;
    PV_PROF(col, 1);
    return 0;
}

/* pv_clock3's body, with the chip model a constant: one copy per model, so the fast paths
 * carry no 8580 branches on a 6581 (and none of the 6581's on an 8580) */
PV_INLINE int clock3Model(pv_sid *s, uint16_t w[3][3], uint8_t e[3][3], const int is6581)
{
    pv_voice *const v = s->v;
#ifdef PV_TIMING
    const uint32_t t0 = PV_NOW();
#endif
    /* voice 0's ring modulation reads voice 2's accumulator before voice 2's output in the
     * same cycle: predictable unless voice 2's output pulls its MSB down (a combined saw;
     * for the plain sawtooth the pulldown changes nothing) */
    const int ring0Unsure = v[0].ringMsbMask && v[2].msbPulldown && v[2].waveform != 2;
    if (s->nextVoiceSync <= 3 || ring0Unsure)
    {
        for (int k = 0; k < 3; k++)
            pv_clock(s, w[k], e[k]);
        return 0;
    }

    uint32_t acc2[3], acc0[3], acc1[3], unused[3];
    if (v[0].ringMsbMask)
    {
        uint32_t a = v[2].acc;
        const uint32_t f = v[2].test ? 0 : v[2].freq;
        for (int k = 0; k < 3; k++)
        {
            a = (a + f) & 0xffffff;
            acc2[k] = a;
        }
    }
    else
        acc2[0] = acc2[1] = acc2[2] = 0;    /* not read: the mask is 0 */
#ifdef PV_TIMING
    const uint32_t t1 = PV_NOW();
#endif
    int fast = wave3(&v[0], acc2, acc0, w, 0, is6581);
    fast += wave3(&v[1], acc0, acc1, w, 1, is6581);
    fast += wave3(&v[2], acc1, unused, w, 2, is6581);
#ifdef PV_TIMING
    const uint32_t t2 = PV_NOW();
#endif
    fast += env3(&v[0], e, 0);
    fast += env3(&v[1], e, 1);
    fast += env3(&v[2], e, 2);
#ifdef PV_TIMING
    const uint32_t t3 = PV_NOW();
    pv_t_pre += t1 - t0;
    pv_t_wave += t2 - t1;
    pv_t_env += t3 - t2;
#endif
    s->nextVoiceSync -= 3;
    return fast;                    /* 0-6: how many of the six parts took the fast path */
}

PV_FAST int pv_clock3(pv_sid *s, uint16_t w[3][3], uint8_t e[3][3])
{
    return s->is6581 ? clock3Model(s, w, e, 1) : clock3Model(s, w, e, 0);
}

/* the checks only: why the next 3 cycles can't take the fast path (a bit per reason) */
int pv_slow_reasons(const pv_sid *s)
{
    int r = 0;
    if (s->nextVoiceSync <= 3) r |= 1 << 1;
    if (s->v[0].ringMsbMask && s->v[2].msbPulldown && s->v[2].waveform != 2) r |= 1 << 2;
    for (int i = 0; i < 3; i++)
    {
        const pv_voice *v = &s->v[i];
        if (v->test && v->shiftRegisterReset - 1 < 3) r |= 1 << 3;
        if (v->shiftPipeline) r |= 1 << 4;
        if (v->waveform > 8 && !noiseLocked(v)) r |= 1 << 5;
        const uint32_t x = v->acc & 0xfffff;
        if (x < 0x80000 && x + 3 * v->freq >= 0x80000) r |= 1 << 6;
        if (v->waveform == 0 && v->floatingTtl - 1 < 3) r |= 1 << 7;
        if (v->newExpPeriod) r |= 1 << 8;
        if (v->statePipeline) r |= 1 << 9;
        if (v->envPipeline) r |= 1 << 10;
        if (v->expPipeline) r |= 1 << 11;
        if (v->resetLfsr) r |= 1 << 12;
        if (v->rate != RATE_NEVER)
        {
            const uint32_t d = v->rate >= v->lfsr ? (uint32_t)v->rate - v->lfsr
                                                  : (uint32_t)v->rate + LFSR_PERIOD - v->lfsr;
            if (d < 3) r |= 1 << 13;
        }
    }
    return r;
}

/* profiling only: some parts of a cycle (1 waveform clock, 2 envelope clock, 4 output) */
PV_FAST void pv_clock_parts(pv_sid *s, uint16_t wave[3], uint8_t env[3], int parts)
{
    const int is6581 = s->is6581;
    pv_voice *const v = s->v;
    if (parts & 1)
    {
        waveClock(&v[0], is6581);
        waveClock(&v[1], is6581);
        waveClock(&v[2], is6581);
    }
    if (parts & 2)
    {
        envClock(&v[0]);
        envClock(&v[1]);
        envClock(&v[2]);
    }
    if (parts & 4)
    {
        wave[0] = (uint16_t)waveOutput(&v[0], v[2].acc, is6581);
        wave[1] = (uint16_t)waveOutput(&v[1], v[0].acc, is6581);
        wave[2] = (uint16_t)waveOutput(&v[2], v[1].acc, is6581);
    }
    env[0] = v[0].counter;
    env[1] = v[1].counter;
    env[2] = v[2].counter;
}

PV_FAST void pv_clock(pv_sid *s, uint16_t wave[3], uint8_t env[3])
{
    const int is6581 = s->is6581;
    pv_voice *const v = s->v;
    v[0].waveRun = v[1].waveRun = v[2].waveRun = 0;     /* pv_clock3's runs: unknown */
    v[0].envRun = v[1].envRun = v[2].envRun = 0;

    waveClock(&v[0], is6581);
    waveClock(&v[1], is6581);
    waveClock(&v[2], is6581);
    envClock(&v[0]);
    envClock(&v[1]);
    envClock(&v[2]);

    /* residfp's order: each voice's output sees the voice before it after its output */
    wave[0] = (uint16_t)waveOutput(&v[0], v[2].acc, is6581);
    wave[1] = (uint16_t)waveOutput(&v[1], v[0].acc, is6581);
    wave[2] = (uint16_t)waveOutput(&v[2], v[1].acc, is6581);
    env[0] = v[0].counter;
    env[1] = v[1].counter;
    env[2] = v[2].counter;

    if (--s->nextVoiceSync == 0)
        voiceSync(s, 1);
}
