/*
 * picosid-grue: the SID's three voices in flat C99. See pvoice.h.
 *
 * Ported from reSIDfp (libsidplayfp) WaveformGenerator and EnvelopeGenerator:
 * Copyright 2011-2025 Leandro Nini, 2007-2010 Antti Lankila, 2004 Dag Lem.
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 *
 * WHY THIS FILE LOOKS THE WAY IT DOES
 *
 * Core 0 runs the C64's bus and these voices. At 300 MHz it has about 304 CPU cycles per
 * SID cycle (PAL: 985 kHz), and reading the bus takes part of that. residfp's own voice
 * code costs about 478 per SID cycle on the board, and a plain per-cycle port of it
 * (pv_clock below) still about 370: the Cortex-M33 spends most of that loading and storing
 * each voice's state every cycle. So the voices are clocked three SID cycles at a time
 * (pv_clock3), and in each batch every voice takes a shortcut when nothing rare can happen
 * in it. Core 0 as a whole now needs about 225-245 CPU cycles per SID cycle on typical
 * tunes and about 270 on the heaviest exact ones found in HVSC; one tune (Lft's Scene
 * Spirit on the 8580) still needs the overload rule below for long stretches.
 *
 * Every shortcut gives the same result as the per-cycle code, bit for bit, every cycle:
 * the outputs, OSC3 and ENV3, and the whole state after each batch. firmware/host/pvcheck
 * checks that against residfp-grue, on tune dumps and on long runs of random writes. The
 * one exception is the overload rule (at the end of this comment), which is only on while
 * core 0 is behind the bus.
 *
 * Words used below:
 *  - batch: the 3 SID cycles pv_clock3 runs. The caller (sidpipe.h) runs single cycles
 *    with pv_clock up to each register write, so every write lands on its exact cycle.
 *  - run: how many more cycles an oscillator (waveRun) or an envelope (envRun) may take its
 *    fast path before something rare can happen. It is worked out once (waveRunFrom,
 *    envRunFrom) and then counted down, so most batches do no checking at all. A register
 *    write zeroes only the runs it can affect (pv_write).
 *  - rate match: the envelope's 15-bit LFSR reaching the value of the ADSR rate; that is
 *    when the envelope counter can step. The LFSR is kept as its position in its
 *    32767-step sequence, so the cycles to the next match are a subtraction.
 *  - pipelines (statePipeline, envPipeline, expPipeline, resetLfsr): residfp's model of the
 *    chip's 1-4 cycle delays between a rate match or a gate write and the counter's step.
 *    They are what makes the "ADSR delay bug" exact, and most envelope shortcuts wait until
 *    none of them is pending.
 *  - asleep: an envelope whose next events are known in advance. It skips them, and
 *    envWake works out its state when something needs it (pv_sid.lazyMask).
 *
 * The oscillator, per batch (wave3):
 *  - waveFast3: the three cycles with the state in registers, in four branches: a plain
 *    waveform; a combined waveform through its pulldown table; the test bit holding the
 *    oscillator still (one output for all three cycles); a general branch for the rest.
 *  - A run ends where the exact code does something rare: a noise shift starting
 *    (accumulator bit 19 rising), the floating DAC fading with waveform 0, the test bit's
 *    shift register reset. Noise combined with another waveform writes back into the noise
 *    register every cycle, so it normally takes the exact code; four cases where that
 *    writeback provably changes nothing stay fast (noiseDark, noiseStill, testNoiseStill,
 *    noiseQuiet). Each was added for tunes that overloaded the board, named at each.
 *  - waveShift3: a noise shift under way and nothing else rare: per cycle, in registers.
 *  - waveExact3: the per-cycle code, three times.
 *
 * The envelope, per batch (env3), cheapest first:
 *  - envFast3: no rate match in the batch, so the counter can't change; only the LFSR
 *    counts on.
 *  - envSleep, envStep: an envelope standing still (at the sustain level, or released to 0)
 *    or moving at a fixed period (attack, decay or release with nothing pending) sleeps. It
 *    skips its rate matches, envStep steps its counter at precomputed cycles, and envWake
 *    works out the LFSR, the exponential counter and the pipelines later.
 *  - envMatch3: the batch with a rate match and nothing pending, in closed form.
 *  - envFrozen3: a still envelope with something pending, per cycle, in registers.
 *  - envExact3: the per-cycle code, three times.
 *
 * A whole batch goes to pv_clock three times when the voices can't be done one after
 * another: a hard sync inside the batch, or the ring modulation case in clock3Model.
 *
 * The overload rule (pv_sid.approx; the firmware sets it while core 0 is behind the bus):
 * an envelope step waiting in a pipeline is taken at once instead of 1-4 cycles later
 * (envApprox3, envApproxKeep), which saves the exact batches around each rate match. The
 * LFSR and the rates stay exact; the counter can be off by one step at most, rarely
 * (0.01-0.1% of voice cycles while the rule is on, pvcheck -a). The caller also lets
 * frequency, pulse width and filter writes go up to 2 cycles early then (sidpipe.h).
 *
 * Changing this code: judge speed on the board only (the self-test or a tune bench, the
 * normal build: PV_TIMING itself adds about 80 cycles), and exactness with pvcheck -b on
 * the dumps and long fuzz runs (some bugs showed up only after ~200 M cycles). Code layout
 * alone moves the timings by a few cycles. The history and the measurements are in
 * docs/next-steps.md (from "The voices in flat C") and docs/hvsc-scan2.md.
 */

#include "pvoice.h"

#include <stddef.h>
#ifdef PV_ENVSTAT
/* host (pvcheck): the exact envelope batches by cause (statePipeline, newExpPeriod,
 * envPipeline, expPipeline, resetLfsr, a rate match within 3 cycles), state, and whether
 * the counter stepped; the last two causes outside attack by the exponential period */
#include <stdio.h>
static unsigned long pv_envstat[6][3][2], pv_envper[32][2];
static void __attribute__((destructor)) pv_envstatPrint(void)
{
    static const char *const cause[6] = { "statePipe", "newExp", "envPipe", "expPipe",
                                          "resetLfsr", "match" };
    static const char *const st[3] = { "attack", "decay", "release" };
    for (int c = 0; c < 6; c++)
        for (int s = 0; s < 3; s++)
            if (pv_envstat[c][s][0] | pv_envstat[c][s][1])
                fprintf(stderr, "env exact %-9s %-7s: %8lu no step, %8lu step\n", cause[c], st[s],
                        pv_envstat[c][s][0], pv_envstat[c][s][1]);
    for (int p = 0; p < 32; p++)
        if (pv_envper[p][0] | pv_envper[p][1])
            fprintf(stderr, "  expPeriod %2d: %8lu no step, %8lu step\n", p, pv_envper[p][0], pv_envper[p][1]);
}
#endif

#define PV_INLINE static inline __attribute__((always_inline))

/* Switches for development. The defaults (1) are the firmware. Built with one at 0 (the
 * firmware's PICOSID_EXTRA_DEFS, e.g. "PV_SHIFT3=0"), that shortcut is off, to measure on
 * the board what it saves; the results stay exact either way (PV_KEEP only changes the
 * overload rule). PV_TIMING (the board) and PV_PROFILE and PV_ENVSTAT (pvcheck on the PC)
 * count where the time goes. */
#ifndef PV_SLEEP
#define PV_SLEEP 1      /* envSleep (0: frozen envelopes clocked per match, for timing it) */
#endif
#ifndef PV_RING0
#define PV_RING0 1      /* waveRing0 (0: such batches through pv_clock) */
#endif
#ifndef PV_STEP
#define PV_STEP 1       /* envStep: moving envelopes asleep too (0: per match, for timing it) */
#endif
#ifndef PV_KEEP
#define PV_KEEP 1       /* envApproxKeep (0: the overload rule's step a batch later) */
#endif
#ifndef PV_SHIFT3
#define PV_SHIFT3 1     /* waveShift3 (0: the exact code, for timing the difference) */
#endif

#ifdef PV_TIMING
/* board timing (development): CPU cycles in pv_clock3's parts, from the DWT counter */
uint32_t pv_t_pre, pv_t_wave, pv_t_env;
/* the whole-batch fallback (a sync within 3 cycles, or ring0Unsure), per-voice times, and
 * per voice the batches on each slow path (PV_PROF's parts) */
uint32_t pv_t_fall, pv_n_sync, pv_n_ring0, pv_t_w[3], pv_t_e[3], pv_n_path[3][4];
/* per voice: waveFast3's branches (plain, pulldown, test held, general), waveRunFrom
 * calls, and the runs it gave (0-2, 3-8, 9-29, 30+ cycles) */
uint32_t pv_n_branch[3][4], pv_n_runcalc[3], pv_n_runlen[3][4];
/* per voice, CPU cycles: waveFast3 by branch (4), waveShift3, waveExact3; waveRunFrom */
uint32_t pv_t_cat[3][6], pv_t_runcalc[3];
/* per voice, the envelope: CPU cycles and batches on the fast, frozen and exact paths */
uint32_t pv_t_ecat[3][3], pv_n_ecat[3][3];
static int pv_lastBranch;
#define PV_BRANCH(b) (pv_n_branch[col][b]++, pv_lastBranch = (b))
#define PV_NOW() (*(volatile uint32_t *)0xE0001004u)
#else
#define PV_BRANCH(b) ((void)0)
#endif

#ifdef PV_PROFILE
/* host profiling (pvcheck): per voice, pv_clock3 batches whose oscillator took the exact
 * code, whose envelope did, whose envelope took envFrozen3, and whose oscillator took
 * waveShift3 */
uint64_t pv_prof[3][4];
uint64_t pv_prof_fall;      /* batches run as 3 pv_clock calls (sync, ring0) */
#define PV_PROF(voice, part) (pv_prof[voice][part]++)
#elif defined(PV_TIMING)
#define PV_PROF(voice, part) (pv_n_path[voice][part]++)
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

/* ---------------------------------------------------------------- waveform: per cycle
 *
 * The exact code, one cycle at a time, as residfp. The fast paths below must give what
 * these give. */

/* one cycle of the oscillator (residfp's WaveformGenerator::clock): the accumulator, the
 * noise shift's two phases, and with the test bit the shift register's slow reset */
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

/* one cycle's output (residfp's WaveformGenerator::output): the waveform table, the pulse
 * and noise masks, the combined waveforms' pulldown, OSC3 (a cycle late for the 8580's
 * triangle and sawtooth), the 6581's MSB pulldown, and with waveform 0 the floating DAC's
 * fade. prevAcc: the accumulator ring modulation reads. */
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

/* ---------------------------------------------------------------- envelope
 *
 * The exact code, one cycle at a time, as residfp's EnvelopeGenerator. */

/* the state change a gate write or the attack's peak started, a few cycles later */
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

/* the exponential counter's period: the decay and release slow down at these levels */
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

/* one cycle of the envelope: the pipelines, then the LFSR (a rate match resets it next) */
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

static void envRestore(pv_voice *v);     /* the overload rule (envApproxKeep) */
static void envWake(pv_sid *s, pv_voice *v);

/* Hard sync: an oscillator's MSB rising resets the next voice's accumulator when that
 * voice has its sync bit. Rather than test it every cycle, the cycles to the next possible
 * sync are worked out here (nextVoiceSync), after every write and every sync; pv_clock3
 * hands a batch with one in it to pv_clock. sync = 1: do this cycle's syncs first. */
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
    if (!(s->v[0].sync | s->v[1].sync | s->v[2].sync))
        return;                     /* no voice syncs (after every write: keep it short) */
    for (int i = 0; i < 3; i++)
    {
        const pv_voice *v = &s->v[i];
        if (!s->v[(i + 1) % 3].sync || v->test || v->freq == 0)
            continue;
        const uint32_t t = ((0x7fffff - v->acc) & 0xffffff) / v->freq + 1;
        if (t < (uint32_t)s->nextVoiceSync)
            s->nextVoiceSync = (int32_t)t;
    }
}

/* a control register write ($04, $0B, $12): waveform, test, ring, sync and gate */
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

/* before a write that changes the envelope (a gate change, attack/decay, sustain/release):
 * the exact state, and its run unknown */
PV_INLINE void envTouch(pv_sid *s, pv_voice *v, int i)
{
    if ((s->lazyMask >> i) & 1)
        envWake(s, v);              /* envSleep: the LFSR and the exponential counter */
    if ((s->shadowMask >> i) & 1)
    {
        envRestore(v);              /* the overload rule's early step: the exact state */
        s->shadowMask &= (uint8_t)~(1u << i);
    }
    v->envRun = 0;
}

void pv_write(pv_sid *s, int reg, uint8_t value)
{
    if (reg < 0 || reg > 0x14)
    {
        voiceSync(s, 0);        /* as SidCore::write: after every register */
        return;
    }
    const int i = reg / 7;
    pv_voice *v = &s->v[i];
    /* pv_clock3's runs: unknown again only where the write changes what they were worked
     * out from. waveRunFrom reads no pulse width (a pulse width write keeps the run: Sledged
     * writes $D409 141,000 times a second) except for combined noise standing (noiseStill),
     * and the envelope's only a gate or ADSR change. */
    switch (reg % 7)
    {
    case 0:
        v->waveRun = 0;
        v->freq = (v->freq & 0xff00) | value;
        break;
    case 1:
        v->waveRun = 0;
        v->freq = ((uint32_t)value << 8 & 0xff00) | (v->freq & 0xff);
        break;
    case 2:
        v->pw = (v->pw & 0xf00) | value;
        if (v->waveform > 8)
            v->waveRun = 0;
        break;
    case 3:
        v->pw = ((uint32_t)value << 8 & 0xf00) | (v->pw & 0x0ff);
        if (v->waveform > 8)
            v->waveRun = 0;
        break;
    case 4:
    {
        if ((uint8_t)(value & 1) != v->gate)
            envTouch(s, v, i);
        const uint32_t was = (uint32_t)v->waveform << 4 | (uint32_t)v->test << 3
                           | (uint32_t)v->sync << 1;
        const uint32_t ringWas = v->ringMsbMask;
        writeControl(s, v, value);
        if ((value & 0xfa) != was || v->ringMsbMask != ringWas)
            v->waveRun = 0;
        if ((value & 8) != (was & 8))
            s->v[(i + 1) % 3].waveRun = 0;  /* the next voice's ring source (testNoiseStill) */
        break;
    }
    case 5:
        envTouch(s, v, i);
        v->attack = (value >> 4) & 0x0f;
        v->decay = value & 0x0f;
        if (v->state == PV_ATTACK)
            v->rate = ratePos[v->attack];
        else if (v->state == PV_DECAY_SUSTAIN)
            v->rate = ratePos[v->decay];
        break;
    case 6:
        envTouch(s, v, i);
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
    for (int i = 0; i < 3; i++)       /* the counter and the LFSR stay: the exact ones */
    {
        if ((s->shadowMask >> i) & 1)
            envRestore(&s->v[i]);
        if ((s->lazyMask >> i) & 1)
            envWake(s, &s->v[i]);
    }
    s->shadowMask = 0;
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
    {
        setPulldown(s, &s->v[i]);
        s->v[i].waveRun = 0;        /* worked out through the old table (testNoiseStill) */
    }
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
    s->approx = 0;
    s->shadowMask = 0;
    s->lazyMask = 0;
    s->cycles = 0;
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
        v->stepDir = 0;             /* envStep: no run */
        v->ringSrc = &s->v[(i + 2) % 3];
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

/* For how many cycles from now may the oscillator take the fast path? Until a noise shift
 * starts (accumulator bit 19 rising), the floating DAC fades, or the test bit's shift
 * register reset; never with a shift pending, nor with noise combined with another
 * waveform unless its output is masked off (noiseDark), the test bit holds it still
 * (testNoiseStill) or it stands at frequency 0 (noiseStill). */
#define RUN_FOREVER 0x7fffffffu

/* Noise combined with another waveform under the test bit: the accumulator stands and
 * nothing shifts, but each cycle's writeback copies the output to the noise output
 * (writeShiftRegister), which masks the next output. Once that has settled (the noise
 * output is the last output, and the output it gives is the same again) and no ring
 * modulation moves the table index, every cycle repeats it: the fast path's general
 * branch computes the same. $D418 sample players park all three voices so ($F9: every
 * waveform, test, gate; Dooshek's Techno Mix, Myth, Reiter's tunes): core 0 ran at 65% of
 * real time on them. */
static int testNoiseStill(const pv_voice *v)
{
    if (!v->test || v->noiseOutput != v->waveOut)
        return 0;
    uint32_t ix = v->acc >> 12;
    /* Without triangle and sawtooth (noise+pulse) the table is 0xfff everywhere, so ring
     * modulation moves nothing. Players hold a voice so, $CC/$CF (noise+pulse, test, ring)
     * with the frequency still written every frame: on the 6581 the noise output doesn't
     * mask it off, and the exact cycles put Ziphoid's Indicator part 1, Peter Sanden's
     * Kanke Lakritsnapp and Ne7's Glitch Bitch behind by up to 2.8 s. */
    if (v->ringMsbMask != 0 && (v->waveform & 3) != 0)
    {
        /* ring modulation moves the table index, but a noise output of 0 masks every
         * output to 0 (Warped Speeds: voice 3 at noise+triangle+ring+test). The fast
         * path's general branch computes it per cycle. */
        if (v->noiseOutput == 0 && v->noNoiseOrNoise == 0
            && (v->pulldown == NULL || v->pulldown[0] == 0))
            return 1;
        /* nor does it when the voice it reads has its test bit set too: that accumulator
         * stands. Its test bit going off ends the run (pv_write). Init routines park all
         * three voices so, $9E (noise+triangle, test, ring, sync): Jab's Hermanni spent
         * 0.9 s with every oscillator on the exact code, 541 CPU cycles per SID cycle. */
        if (!v->ringSrc->test)
            return 0;
        ix = (v->acc ^ (~v->ringSrc->acc & v->ringMsbMask)) >> 12;
    }
    uint32_t out = (uint32_t)v->wave[ix] & (v->noPulse | 0xfff) & v->noNoiseOrNoise;
    if (v->pulldown != NULL)
        out = (uint32_t)v->pulldown[out];
    return out == v->waveOut;
}

/* Noise combined with another waveform, dark: the noise output is 0 and the register's
 * output bits are 0 (the writeback has cleared them), the test bit off. The output masks
 * to 0 whatever the accumulator does, so the output is the pulldown of 0 and the writeback
 * clears nothing more; only a shift (bit 19, which ends the run) brings register bits to
 * the output. The fast path's general branch computes the same, without the writeback.
 * The register needn't be empty (locked up): a test bit each frame refills it (JO's First
 * Digi: voice 1 at $F3, every waveform, re-armed by $F9 every frame; the exact cycles put
 * core 0 behind and the board stalled). */
PV_INLINE int noiseDark(const pv_voice *v)
{
    return !v->test && v->noiseOutput == 0 && (v->shiftRegister & ~SHIFT_MASK) == 0;
}

/* Noise combined with another waveform, standing: frequency 0 and no test bit, nothing
 * shifting and no ring modulation, so the accumulator, the table index and the pulse
 * output stand. Once the writeback has settled (the output is the same again, and it
 * clears no more bits of the noise output or the register) every cycle repeats it: the
 * fast path computes the same without the writeback. A pulse width write ends the run (it
 * can change the output). Silent voices are parked so: Bo Mellberg's Ryshka leaves voice 3
 * at $D1 (noise+pulse+triangle, gate) with frequency 0, Zamzara likewise; the exact cycles
 * put core 0 at 345 CPU cycles per SID cycle, over budget, and the board fell behind. */
static int noiseStill(const pv_voice *v)
{
    if (v->test || v->freq != 0 || v->shiftPipeline != 0 || v->ringMsbMask != 0)
        return 0;
    if (v->msbPulldown && (v->acc & 0x800000) && !(v->waveOut & 0x800))
        return 0;                               /* the pulldown is about to clear bit 23 */
    uint32_t out = (uint32_t)v->wave[v->acc >> 12] & (v->noPulse | v->pulseOutput)
        & v->noNoiseOrNoise;
    if (v->pulldown != NULL)
        out = (uint32_t)v->pulldown[out];
    return out == v->waveOut && (v->noiseOutput & out) == v->noiseOutput
        && (v->shiftRegister & (SHIFT_MASK | noiseWriteback(out))) == v->shiftRegister;
}

/* Combined noise locked up (noiseDark, the whole register 0), after a shift (shiftLatch
 * and testOrReset 0) and with the output 0: a noise shift then shifts zeros into zeros and
 * writes back a 0, and the output stays 0. Only shiftPipeline moves (2, 1, 0): the fast
 * path keeps it (shiftPipe3), for a control write may change the waveform before its phase
 * 2, which then writes the new waveform's output back into the register (fuzz seed 191
 * found that: a pipeline left at 0 put the 6581's MSB pulldown and the sync out of step).
 * So the shifts need no exact cycles. Jammer's Warped Speeds holds voices at noise+tri+saw
 * ($E0/$F0) for seconds: each bit 19 rise sent the voice to the exact code, a quarter of
 * its batches in the tune's heaviest part. */
PV_INLINE int noiseQuiet(const pv_voice *v)
{
    return v->waveform > 8 && !v->test
        && (v->shiftRegister | v->noiseOutput | v->waveOut | v->shiftLatch | v->testOrReset) == 0
        && (v->pulldown == NULL || v->pulldown[0] == 0);
}

/* combined noise on the fast path: the shift pipeline as the exact code leaves it after the
 * batch (bit 19 rising in its last cycle: 2, in its second: 1; one from before has run out).
 * Only a quiet voice's runs pass a rise (noiseQuiet); its phases change nothing else. */
PV_INLINE void shiftPipe3(pv_voice *v, const uint32_t accOut[3])
{
    if (v->waveform > 8)
        v->shiftPipeline = ((accOut[2] & ~accOut[1]) & 0x80000) ? 2
                         : ((accOut[1] & ~accOut[0]) & 0x80000) ? 1 : 0;
}

/* the oscillator's run (see RUN_FOREVER's comment above): 0 = the exact code now */
static uint32_t waveRunFrom(const pv_voice *v)
{
    if ((v->shiftPipeline && !noiseQuiet(v))
        || (v->waveform > 8 && !noiseDark(v) && !testNoiseStill(v) && !noiseStill(v)))
        return 0;
    uint32_t run = RUN_FOREVER;
    if (v->waveform == 0 && v->floatingTtl != 0 && v->floatingTtl - 1 < run)
        run = v->floatingTtl - 1;               /* the fade comes in cycle ttl */
    if (v->test)
    {
        if (v->shiftRegisterReset != 0 && v->shiftRegisterReset - 1 < run)
            run = v->shiftRegisterReset - 1;
    }
    else if (v->freq != 0 && !noiseQuiet(v))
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
        PV_BRANCH(0);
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
        shiftPipe3(v, accOut);
        return;
    }

    if (v->waveform != 0 && !test && !v->msbPulldown)
    {
        PV_BRANCH(1);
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
        shiftPipe3(v, accOut);
        return;
    }

    if (test && v->waveform != 0 && v->ringMsbMask == 0)
    {
        PV_BRANCH(2);
        /* the test bit holds the accumulator and no ring modulation moves the index: every
         * cycle computes the same output (pulse 0xfff), so once for the 3. Not when the MSB
         * pulldown would clear bit 23 (the index moves after the first cycle). The $D418
         * sample players' parked voices ($F9) live here: per cycle this cost core 0 ~110
         * CPU cycles per SID cycle. */
        const uint32_t ix = acc >> 12;
        const uint32_t mask = (v->noPulse | 0xfff) & v->noNoiseOrNoise;
        uint32_t out = (uint32_t)v->wave[ix] & mask;
        if (v->pulldown != NULL)
            out = (uint32_t)v->pulldown[out];
        uint32_t msbRising = v->msbRising;
        int still = 1;
        if (v->msbPulldown && (out & 0x800) == 0)
        {
            if (acc & 0x800000)
                still = 0;
            msbRising = 0;
        }
        if (still)
        {
            for (int k = 0; k < 3; k++)
            {
                w[k][col] = (uint16_t)out;
                accOut[k] = acc;
            }
            if (pipe8580)
                v->triSawPipeline = (uint32_t)v->wave[ix];
            v->testOrReset = 1;
            if (v->shiftRegisterReset != 0)
                v->shiftRegisterReset -= 3;
            v->pulseOutput = ((acc >> 12) >= pw) ? 0xfff : 0x000;
            v->waveOut = out;
            v->osc3 = out;
            v->msbRising = (uint8_t)msbRising;
            return;
        }
    }

    PV_BRANCH(3);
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
        if (!test)
            shiftPipe3(v, accOut);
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

/* One envelope's 3 cycles on the exact code */
static void envExact3(pv_voice *v, uint8_t e[3][3], int col)
{
    for (int k = 0; k < 3; k++)
    {
        envClock(v);
        e[k][col] = v->counter;
    }
}

/* One envelope's 3 cycles without a rate match: the counter stays, the LFSR counts on */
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
#ifdef PV_TIMING
    uint32_t tw0 = PV_NOW();
#endif
    if (v->waveRun < 3)
    {
        v->waveRun = waveRunFrom(v);
#ifdef PV_TIMING
        pv_n_runcalc[col]++;
        pv_n_runlen[col][v->waveRun < 3 ? 0 : v->waveRun < 9 ? 1 : v->waveRun < 30 ? 2 : 3]++;
        const uint32_t twr = PV_NOW();
        pv_t_runcalc[col] += twr - tw0;
        tw0 = twr;
#endif
    }
    if (v->waveRun >= 3)
    {
        waveFast3(v, prevAcc, accOut, w, col, is6581);
        if (v->waveRun != RUN_FOREVER)
            v->waveRun -= 3;
#ifdef PV_TIMING
        pv_t_cat[col][pv_lastBranch] += PV_NOW() - tw0;
#endif
        return 1;
    }
    v->waveRun = 0;
    if (PV_SHIFT3 && shiftOk(v))
    {
        waveShift3(v, prevAcc, accOut, w, col, is6581);
        PV_PROF(col, 2 + 1);
#ifdef PV_TIMING
        pv_t_cat[col][4] += PV_NOW() - tw0;
#endif
        return 1;
    }
    waveExact3(v, prevAcc, accOut, w, col, is6581);
    PV_PROF(col, 0);
#ifdef PV_TIMING
    pv_t_cat[col][5] += PV_NOW() - tw0;
#endif
    return 0;
}

/* A batch with the rate match in it (envRunFrom: 0-2 cycles to it) and nothing pending:
 * the counter can't step in these 3 cycles (a step comes 3 or more cycles after the match),
 * so the batch is the counter 3 times, and the match's effects (the LFSR reset, then the
 * exponential counter or, in attack, the envelope pipeline) in closed form. As envClock
 * cycle by cycle, for a rate of 2 or more (the LFSR then can't match again in the batch). */
PV_INLINE int envMatchOk(const pv_voice *v)
{
    return !(v->newExpPeriod | v->statePipeline | v->envPipeline | v->expPipeline | v->resetLfsr)
        && v->rate >= 2;
}

static __attribute__((noinline)) void envMatch3(pv_voice *v, uint8_t e[3][3], int col, uint32_t r)
{
    const uint8_t c = v->counter;
    v->env3 = c;
    e[0][col] = e[1][col] = e[2][col] = c;
    if (r == 2)                     /* the match in the last cycle */
    {
        v->lfsr = v->rate;
        v->resetLfsr = 1;
        return;
    }
    /* the cycle after the match: the LFSR reset, then the counter's pipelines */
    uint32_t envPipe = 0, expPipe = 0, expCounter = v->expCounter;
    const uint32_t state = v->state;
    if (state == PV_ATTACK)
    {
        expCounter = 0;
        envPipe = 2;
    }
    else if (v->counterEnabled && ++expCounter == v->expPeriod)
        expPipe = v->expPeriod != 1 ? 2 : 1;
    uint32_t lfsr = 1;
    if (r == 0)                     /* and one cycle more */
    {
        if (envPipe)
            envPipe = 1;
        else if (expPipe == 2)
            expPipe = 1;
        else if (expPipe == 1)
        {
            expPipe = 0;
            expCounter = 0;
            if ((state == PV_DECAY_SUSTAIN && c != v->sustain) || state == PV_RELEASE)
                envPipe = 1;
        }
        lfsr = 2;
    }
    v->lfsr = (uint16_t)lfsr;
    v->resetLfsr = 0;
    v->expCounter = expCounter;
    v->envPipeline = envPipe;
    v->expPipeline = expPipe;
}

/* Overload (pv_sid.approx, set while core 0 is behind the bus): an envelope batch off the
 * fast path takes what is pending (the envelope's pipeline, the exponential counter's, the
 * LFSR reset) and a rate match inside the batch at once, without the 1-4 cycle pipeline
 * delays, and holds the counter for the 3 cycles. The LFSR keeps its exact timing, so the
 * rates stay exact; only the counter steps move by a few cycles. A state change
 * (statePipeline, after a gate write or at the attack's peak) still goes the exact way. */
PV_INLINE void envApproxStep(pv_voice *v, uint32_t *counter, uint32_t *enabled)
{
    if (!*enabled)
        return;
    if (v->state == PV_ATTACK)
    {
        *counter = (*counter + 1) & 0xff;
        if (*counter == 0xff)
        {
            v->nextState = PV_DECAY_SUSTAIN;
            v->statePipeline = 3;
        }
    }
    else
    {
        *counter = (*counter - 1) & 0xff;
        if (*counter == 0)
            *enabled = 0;
    }
    switch (*counter)               /* setExpCounter, taken at once */
    {
    case 0xff:
    case 0x00: v->expPeriod = 1; break;
    case 0x5d: v->expPeriod = 2; break;
    case 0x36: v->expPeriod = 4; break;
    case 0x1a: v->expPeriod = 8; break;
    case 0x0e: v->expPeriod = 16; break;
    case 0x06: v->expPeriod = 30; break;
    }
}

/* the rate match's effect: in attack a counter step, else the exponential counter */
PV_INLINE void envApproxMatch(pv_voice *v, uint32_t *counter, uint32_t *enabled)
{
    if (v->state == PV_ATTACK)
    {
        v->expCounter = 0;
        envApproxStep(v, counter, enabled);
    }
    else if (*enabled && ++v->expCounter == v->expPeriod)
    {
        v->expCounter = 0;
        if ((v->state == PV_DECAY_SUSTAIN && *counter != v->sustain) || v->state == PV_RELEASE)
            envApproxStep(v, counter, enabled);
    }
}

static __attribute__((noinline)) void envApprox3(pv_voice *v, uint8_t e[3][3], int col)
{
    uint32_t counter = v->counter, enabled = v->counterEnabled;
    if (v->envPipeline)
    {
        v->envPipeline = 0;
        envApproxStep(v, &counter, &enabled);
    }
    if (v->expPipeline)
    {
        v->expPipeline = 0;
        v->expCounter = 0;
        if ((v->state == PV_DECAY_SUSTAIN && counter != v->sustain) || v->state == PV_RELEASE)
            envApproxStep(v, &counter, &enabled);
    }
    const uint32_t rate = v->rate;
    uint32_t lfsr = v->lfsr;
    if (v->resetLfsr)               /* the match was in the last cycle: the reset now */
    {
        v->resetLfsr = 0;
        envApproxMatch(v, &counter, &enabled);
        lfsr = rate < 3 ? rate : 3;
    }
    else
    {
        const uint32_t d = rate >= lfsr ? rate - lfsr : rate + LFSR_PERIOD - lfsr;
        if (d >= 3)
        {
            lfsr += 3;
            if (lfsr >= LFSR_PERIOD)
                lfsr -= LFSR_PERIOD;
        }
        else                        /* the match in cycle d, the reset after it */
        {
            envApproxMatch(v, &counter, &enabled);
            lfsr = 2 - d;
            if (lfsr > rate)
                lfsr = rate;
        }
    }
    v->lfsr = (uint16_t)lfsr;
    v->counter = (uint8_t)counter;
    v->counterEnabled = (uint8_t)enabled;
    v->env3 = (uint8_t)counter;
    e[0][col] = e[1][col] = e[2][col] = (uint8_t)counter;
}

/* Overload, a batch with the rate match and nothing pending: envMatch3 has left the
 * envelope as the exact code has it, its step still in a pipeline. A gate write before the
 * next clock reads those pipelines (a release step pending at a gate-on becomes an attack
 * step), so the state is kept in the voice's shadow and pv_write puts it back for a write
 * to the voice's envelope registers. Then the step is taken at once, and the next batches
 * take the fast path. Without the shadow each gate toggle near a match moved the counter
 * by 1-2, and the moves added up (Warped Speeds: off by up to 36). */
static __attribute__((noinline)) void envApproxKeep(pv_sid *s, pv_voice *v, int col)
{
    v->shadow.expCounter = v->expCounter;
    v->shadow.expPeriod = v->expPeriod;
    v->shadow.statePipeline = v->statePipeline;
    v->shadow.envPipeline = v->envPipeline;
    v->shadow.expPipeline = v->expPipeline;
    v->shadow.lfsr = v->lfsr;
    v->shadow.counter = v->counter;
    v->shadow.counterEnabled = v->counterEnabled;
    v->shadow.resetLfsr = v->resetLfsr;
    v->shadow.nextState = v->nextState;
    s->shadowMask |= (uint8_t)(1u << col);

    uint32_t counter = v->counter, enabled = v->counterEnabled;
    if (v->envPipeline)
    {
        v->envPipeline = 0;
        envApproxStep(v, &counter, &enabled);
    }
    else if (v->expPipeline)
    {
        v->expPipeline = 0;
        v->expCounter = 0;
        if ((v->state == PV_DECAY_SUSTAIN && counter != v->sustain) || v->state == PV_RELEASE)
            envApproxStep(v, &counter, &enabled);
    }
    else                            /* resetLfsr: the match in the last cycle */
    {
        v->resetLfsr = 0;
        v->lfsr = 0;                /* as the reset cycle leaves it, before its count */
        envApproxMatch(v, &counter, &enabled);
    }
    v->counter = (uint8_t)counter;
    v->counterEnabled = (uint8_t)enabled;
}

static __attribute__((noinline)) void envRestore(pv_voice *v)
{
    v->expCounter = v->shadow.expCounter;
    v->expPeriod = v->shadow.expPeriod;
    v->statePipeline = v->shadow.statePipeline;
    v->envPipeline = v->shadow.envPipeline;
    v->expPipeline = v->shadow.expPipeline;
    v->lfsr = v->shadow.lfsr;
    v->counter = v->shadow.counter;
    v->counterEnabled = v->shadow.counterEnabled;
    v->resetLfsr = v->shadow.resetLfsr;
    v->nextState = v->shadow.nextState;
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

/* A frozen envelope (envFrozen) with nothing pending sleeps: it takes the fast path with
 * no rate matches, and envWake works out the LFSR and the exponential counter from the
 * cycles slept when something needs them (a write to the voice's envelope registers, a
 * single cycle, or LAZY_RUN cycles passing). Its counter can't change while it sleeps.
 * The matches are periodic: with the LFSR at L, the first comes in cycle rate - L (the
 * LFSR counts up, wrapping at LFSR_PERIOD), and then every rate + 1 cycles: the match
 * cycle holds the LFSR at the rate, and the next resets it and counts it to 1. Each reset
 * counts the exponential counter (counter enabled), which reaching its period starts its
 * pipeline: 2 cycles (1 at period 1), then it is 0 again. Rate 3 or more: the pipeline
 * ends before the next reset. Bit-exact, and in both modes: a sustained note or a voice
 * released to 0 had a slow batch every rate + 1 cycles (every third batch at rate 0). */
#ifndef LAZY_RUN               /* a small one (-DLAZY_RUN=37u) tests envWake hard */
#define LAZY_RUN 0xffffffu          /* the longest sleep before a wake and a new sleep */
#endif

PV_INLINE int envSleepOk(const pv_voice *v)
{
    return envFrozen(v) && !(v->expPipeline | v->resetLfsr)
        && v->rate >= 3 && v->rate != RATE_NEVER;
}

static __attribute__((noinline)) void envSleep(pv_sid *s, pv_voice *v, uint8_t e[3][3], int col)
{
    v->stepDir = 0;                 /* still (envStep: a moving one) */
    v->lazyAt = s->cycles;          /* this batch's first cycle */
    v->lazyLfsr = v->lfsr;
    s->lazyMask |= (uint8_t)(1u << col);
    envFast3(v, e, col);            /* the LFSR: unused until envWake */
    v->envRun = LAZY_RUN;
}

static __attribute__((noinline)) void envWake(pv_sid *s, pv_voice *v)
{
    s->lazyMask &= (uint8_t)~(1u << (v - s->v));
    v->envRun = 0;
    const int stepping = v->stepDir != 0;   /* envStep: the next step not run yet */
    v->stepDir = 0;
    const uint32_t n = s->cycles - v->lazyAt;          /* cycles run asleep */
    const uint32_t r = v->rate, l0 = v->lazyLfsr;
    const uint32_t m0 = r >= l0 ? r - l0 : r + LFSR_PERIOD - l0;   /* the first match */
    if (n <= m0)                    /* no match yet */
    {
        const uint32_t l = l0 + n;
        v->lfsr = (uint16_t)(l >= LFSR_PERIOD ? l - LFSR_PERIOD : l);
        return;
    }
    const uint32_t t = r + 1;       /* match to match */
    const uint32_t since = n - 1 - m0;                  /* cycles run after the first match */
    const uint32_t o = since % t;   /* 0: the last cycle run was a match */
    if (o == 0)
    {
        v->lfsr = (uint16_t)r;
        v->resetLfsr = 1;
    }
    else
        v->lfsr = (uint16_t)o;
    if (since == 0 || !v->counterEnabled)
        return;
    if (stepping && v->state == PV_ATTACK)
    {
        /* one match before the step: its reset (the exponential counter 0, the envelope
         * pipeline 2), then the pipeline counting down (since 1-2) */
        v->expCounter = 0;
        v->envPipeline = 3 - since;
        return;
    }
    const uint32_t resets = (since - 1) / t + 1;
    const uint32_t q = (since - 1) % t;                 /* cycles after the last reset */
    const uint32_t p = v->expPeriod, e0 = v->expCounter;
    if (e0 >= p)                    /* past the period (a shorter one came): no match */
    {
        v->expCounter = e0 + resets;
        return;
    }
    const uint32_t c = (e0 + resets) % p;
    const uint32_t pipe = p != 1 ? 2 : 1;
    if (c == 0 && q < pipe)         /* the last reset reached the period: its pipeline runs */
    {
        v->expCounter = p;
        v->expPipeline = pipe - q;
    }
    else if (stepping && c == 0 && q == pipe)
    {
        v->expCounter = 0;          /* the pipeline ended: the envelope pipeline, the step next */
        v->envPipeline = 1;
    }
    else
        v->expCounter = c;
}

/* A moving envelope (attack; decay or release with the counter enabled) with nothing
 * pending steps at a fixed period: in attack 3 cycles after each rate match (the reset,
 * the envelope pipeline 2, 1, the step), in decay and release 3 cycles after the match
 * whose reset brings the exponential counter to its period (4 above period 1: the
 * exponential pipeline is 2 there), so every rate + 1 cycles times the period. After each
 * step the state is the same: nothing pending, the exponential counter 0, the LFSR 3 (4).
 * So the envelope sleeps as envSleep's does, its counter stepping at those cycles
 * (envStep3, pv_clock), and envWake works out the pipelines from the last step. The run
 * stops before a step that would change more than the counter: to a period threshold
 * (setExpCounter), 0xff, 0 or the sustain level. Jammer's Warped Speeds runs two voices
 * in fast attacks and releases: about half their batches were slow. */
PV_INLINE uint32_t envStepRun(const pv_voice *v, uint32_t done)
{
    if (!v->stepsLeft)
        return 0;                   /* the next step is a special one: wake before it */
    const uint32_t r = v->stepAt - done;
    return r < LAZY_RUN ? r : LAZY_RUN;
}

static uint32_t envStepsAllowed(const pv_voice *v)
{
    static const uint8_t special[7] = { 0x00, 0x06, 0x0e, 0x1a, 0x36, 0x5d, 0xff };
    const uint32_t c = v->counter;
    if (v->state == PV_ATTACK)
    {
        for (int i = 0; i < 7; i++)
            if (special[i] > c)
                return special[i] - c - 1;
        return 0;                   /* 0xff: the next step wraps to 0 */
    }
    uint32_t below = 0;
    for (int i = 6; i >= 0; i--)
        if (special[i] < c)
        {
            below = special[i];
            break;
        }
    if (c == 0)
        return 0;
    if (v->state == PV_DECAY_SUSTAIN && v->sustain < c && v->sustain > below)
        below = v->sustain;
    return c - below - 1;
}

PV_INLINE int envStepOk(const pv_voice *v)
{
    if (v->newExpPeriod | v->statePipeline | v->envPipeline | v->expPipeline | v->resetLfsr)
        return 0;
    if (!v->counterEnabled || v->rate < 3 || v->rate == RATE_NEVER)
        return 0;
    if (v->state == PV_ATTACK)
        return v->counter < 0xff;
    if (v->expCounter >= v->expPeriod)
        return 0;                   /* past the period (a shorter one came): no step soon */
    return v->state == PV_RELEASE || v->counter != v->sustain;
}

/* the step: the counter, and the state after it as the new anchor */
PV_INLINE void envStepDo(pv_voice *v)
{
    v->counter = (uint8_t)(v->counter + v->stepDir);
    v->lazyAt = v->stepAt + 1;
    v->lazyLfsr = v->stepLfsr;
    v->expCounter = 0;
    v->stepAt += v->stepEvery;
    v->stepsLeft--;
}

/* the batch with the rate match (0-2 cycles away) and nothing pending: the run starts; its
 * first step is 3 or more cycles after the match, so not in this batch */
static __attribute__((noinline)) int envStepStart(pv_sid *s, pv_voice *v, uint8_t e[3][3], int col)
{
    const uint32_t steps = envStepsAllowed(v);
    if (steps == 0)
        return 0;
    const uint32_t c = s->cycles, r = v->rate, l0 = v->lfsr;
    const uint32_t m0 = r >= l0 ? r - l0 : r + LFSR_PERIOD - l0;
    const uint32_t t = r + 1;
    uint32_t first;
    if (v->state == PV_ATTACK)
    {
        first = m0 + 3;
        v->stepEvery = t;
        v->stepLfsr = 3;
        v->stepDir = 1;
    }
    else
    {
        const uint32_t p = v->expPeriod, pipe = p != 1 ? 2 : 1;
        first = m0 + (p - v->expCounter - 1) * t + pipe + 2;
        v->stepEvery = p * t;
        v->stepLfsr = (uint8_t)(pipe + 2);
        v->stepDir = -1;
    }
    v->stepAt = c + first;
    v->stepsLeft = (uint16_t)(steps < 0xffff ? steps : 0xffff);
    v->lazyAt = c;
    v->lazyLfsr = l0;
    s->lazyMask |= (uint8_t)(1u << col);
    envFast3(v, e, col);            /* the counter 3 times; the LFSR: unused until envWake */
    v->envRun = envStepRun(v, c + 3);
    return 1;
}

/* a run's batch with its step in it (0-2 cycles from the batch's start) */
static __attribute__((noinline)) void envStep3(pv_sid *s, pv_voice *v, uint8_t e[3][3], int col)
{
    const uint32_t k0 = v->stepAt - s->cycles;
    const uint8_t c0 = v->counter;
    envStepDo(v);
    const uint8_t c1 = v->counter;
    e[0][col] = k0 > 0 ? c0 : c1;
    e[1][col] = k0 > 1 ? c0 : c1;
    e[2][col] = c1;
    v->env3 = k0 <= 1 ? c1 : c0;    /* the counter after the batch's second cycle */
    v->envRun = envStepRun(v, s->cycles + 3);
}

/* pv_clock's envelope cycle (cycle number now) with an envelope asleep: one copy out of
 * line (inlined, pv_clock's six envClocks took 3.4 KB more) */
static __attribute__((noinline)) void envClockLazy(pv_sid *s, uint32_t now)
{
    for (int i = 0; i < 3; i++)
    {
        pv_voice *v = &s->v[i];
        if (!((s->lazyMask >> i) & 1))
            envClock(v);
        else if (!v->stepDir)
            ;                       /* asleep: its counter can't change */
        else if (!v->stepsLeft || v->stepAt - now >= LAZY_RUN)
        {
            envWake(s, v);          /* a special step next (or the LAZY_RUN test's wake) */
            envClock(v);
        }
        else
        {
            v->env3 = v->counter;
            if (now == v->stepAt)
            {
                envStepDo(v);
                v->envRun = envStepRun(v, now + 1);
            }
        }
    }
}

#ifdef PV_TIMING
#define PV_ECAT(c) (pv_t_ecat[col][c] += PV_NOW() - te0, pv_n_ecat[col][c]++)
#else
#define PV_ECAT(c) ((void)0)
#endif

/* an envelope's batch off the fast path, the rarer cases (frozen with something pending,
 * the exact code): one copy out of line. Inlined in each of the six env3 calls they took
 * 1-2 KB more, and the RAM's 8 KB .bss alignment can turn that into 8 KB. */
static __attribute__((noinline)) int envRest3(pv_voice *v, uint8_t e[3][3], int col)
{
#ifdef PV_TIMING
    const uint32_t te0 = PV_NOW();
#endif
    if (envFrozen(v))
    {
        envFrozen3(v, e, col);
        v->envRun = 0;
        PV_PROF(col, 2);
        PV_ECAT(1);
        return 1;
    }
#ifdef PV_ENVSTAT
    const int cause = v->statePipeline ? 0 : v->newExpPeriod ? 1 : v->envPipeline ? 2
                    : v->expPipeline ? 3 : v->resetLfsr ? 4 : 5;
    const uint8_t c0 = v->counter;
    const int st = v->state;
    const uint32_t per = v->expPeriod;
#endif
    envExact3(v, e, col);
#ifdef PV_ENVSTAT
    pv_envstat[cause][st][v->counter != c0]++;
    if (cause >= 4 && st != PV_ATTACK)
        pv_envper[per > 30 ? 31 : per][v->counter != c0]++;
#endif
    v->envRun = 0;
    PV_PROF(col, 1);
    PV_ECAT(2);
    return 0;
}

/* One envelope's 3 cycles: the cheapest path that is valid now (the list at the top of
 * the file). Returns 1 if it took a fast path (for the statistics only). */
PV_INLINE int env3(pv_sid *s, pv_voice *v, uint8_t e[3][3], int col, int approx)
{
#ifdef PV_TIMING
    const uint32_t te0 = PV_NOW();
#endif
    if (v->envRun < 3)
    {
        if ((s->lazyMask >> col) & 1)
        {
            if (v->stepDir && v->stepsLeft && v->stepAt - s->cycles < 3)
            {
                envStep3(s, v, e, col);
                PV_ECAT(0);
                return 1;
            }
            envWake(s, v);
        }
        v->envRun = envRunFrom(v);
    }
    if (v->envRun >= 3)
    {
        envFast3(v, e, col);
        if (v->envRun != RUN_FOREVER)
            v->envRun -= 3;
        PV_ECAT(0);
        return 1;
    }
    if (PV_SLEEP && envSleepOk(v))
    {
        envSleep(s, v, e, col);
        PV_ECAT(1);
        return 1;
    }
    if (PV_STEP && envStepOk(v) && envStepStart(s, v, e, col))
    {
        PV_ECAT(1);
        return 1;
    }
    if (approx && !(v->statePipeline | v->newExpPeriod))
    {
        if (envMatchOk(v))
        {
            envMatch3(v, e, col, v->envRun);
            if (PV_KEEP && (v->resetLfsr | v->envPipeline | v->expPipeline))
                envApproxKeep(s, v, col);
        }
        else
            envApprox3(v, e, col);
        v->envRun = 0;
        PV_ECAT(1);
        return 1;
    }
    if (envMatchOk(v))
    {
        envMatch3(v, e, col, v->envRun);
        v->envRun = 0;
        PV_PROF(col, 2);
        PV_ECAT(1);
        return 1;
    }
    return envRest3(v, e, col);
}

/* Voice 1 ring-modulated by voice 3, and voice 3's output pulls its accumulator's MSB down
 * (a combined sawtooth on the 6581): voice 1 reads voice 3's accumulator after voice 3's
 * output in the cycle before, so it can't be worked out ahead. With voice 3 reading no
 * other voice (its ring mask 0) the batch takes voice 3 first, then voice 1 with voice 3's
 * accumulator after each output (and this cycle's step), then voice 2. Before, every such
 * batch went to pv_clock 3 times: JosSs's YeyuyS (6581) holds it for stretches, ~1,300 CPU
 * cycles a batch, and core 0 fell ~850 bus words behind. One copy (the 6581's only: the
 * pulldown is the 6581's). */
static __attribute__((noinline)) int waveRing0(pv_sid *s, uint16_t w[3][3])
{
    pv_voice *const v = s->v;
    static const uint32_t none[3] = { 0, 0, 0 };
    uint32_t out2[3], acc2[3], acc0[3], acc1[3];
    const uint32_t a = v[2].acc;
    const uint32_t f = v[2].test ? 0 : v[2].freq;
    int fast = wave3(&v[2], none, out2, w, 2, 1);
    acc2[0] = (a + f) & 0xffffff;
    acc2[1] = (out2[0] + f) & 0xffffff;
    acc2[2] = (out2[1] + f) & 0xffffff;
    fast += wave3(&v[0], acc2, acc0, w, 0, 1);
    fast += wave3(&v[1], acc0, acc1, w, 1, 1);
    return fast;
}

/* pv_clock3's body, with the chip model a constant: one copy per model, so the fast paths
 * carry no 8580 branches on a 6581 (and none of the 6581's on an 8580) */
PV_INLINE int clock3Model(pv_sid *s, uint16_t w[3][3], uint8_t e[3][3], const int is6581)
{
    pv_voice *const v = s->v;
#ifdef PV_TIMING
    const uint32_t t0 = PV_NOW();
#endif
    s->shadowMask = 0;
    /* voice 0's ring modulation reads voice 2's accumulator before voice 2's output in the
     * same cycle: predictable unless voice 2's output pulls its MSB down (a combined saw;
     * for the plain sawtooth the pulldown changes nothing) */
    const int ring0Unsure = v[0].ringMsbMask && v[2].msbPulldown && v[2].waveform != 2;
    if (s->nextVoiceSync <= 3 || (ring0Unsure && (!PV_RING0 || v[2].ringMsbMask)))
    {
#ifdef PV_TIMING
        if (s->nextVoiceSync <= 3)
            pv_n_sync++;
        else
            pv_n_ring0++;
#endif
#ifdef PV_PROFILE
        pv_prof_fall++;
#endif
        for (int k = 0; k < 3; k++)
            pv_clock(s, w[k], e[k]);
#ifdef PV_TIMING
        pv_t_fall += PV_NOW() - t0;
#endif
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
#ifdef PV_TIMING
    uint32_t ta, tb, tc;
#define PV_LAP(acc_, from_, to_) (to_ = PV_NOW(), acc_ += to_ - from_)
#else
#define PV_LAP(acc_, from_, to_) ((void)0)
#endif
    int fast;
    if (ring0Unsure)
    {
        fast = waveRing0(s, w);     /* voice 3 first (it reads no voice: see above) */
        PV_LAP(pv_t_w[0], t1, tc);
    }
    else
    {
        fast = wave3(&v[0], acc2, acc0, w, 0, is6581);
        PV_LAP(pv_t_w[0], t1, ta);
        fast += wave3(&v[1], acc0, acc1, w, 1, is6581);
        PV_LAP(pv_t_w[1], ta, tb);
        fast += wave3(&v[2], acc1, unused, w, 2, is6581);
        PV_LAP(pv_t_w[2], tb, tc);
    }
#ifdef PV_TIMING
    const uint32_t t2 = tc;
#endif
    const int approx = s->approx;
    fast += env3(s, &v[0], e, 0, approx);
    PV_LAP(pv_t_e[0], t2, ta);
    fast += env3(s, &v[1], e, 1, approx);
    PV_LAP(pv_t_e[1], ta, tb);
    fast += env3(s, &v[2], e, 2, approx);
    PV_LAP(pv_t_e[2], tb, tc);
#undef PV_LAP
#ifdef PV_TIMING
    const uint32_t t3 = tc;
    pv_t_pre += t1 - t0;
    pv_t_wave += t2 - t1;
    pv_t_env += t3 - t2;
#endif
    s->nextVoiceSync -= 3;
    s->cycles += 3;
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
    if (s->v[0].ringMsbMask && s->v[2].msbPulldown && s->v[2].waveform != 2
        && s->v[2].ringMsbMask) r |= 1 << 2;
    for (int i = 0; i < 3; i++)
    {
        const pv_voice *v = &s->v[i];
        if (v->test && v->shiftRegisterReset - 1 < 3) r |= 1 << 3;
        if (v->shiftPipeline) r |= 1 << 4;
        if (v->waveform > 8 && !noiseDark(v) && !testNoiseStill(v) && !noiseStill(v)) r |= 1 << 5;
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

/* One SID cycle on the exact code, residfp's order: the reference every fast path must
 * equal. The firmware runs it for the 0-2 cycles before a register write. */
PV_FAST void pv_clock(pv_sid *s, uint16_t wave[3], uint8_t env[3])
{
    const int is6581 = s->is6581;
    pv_voice *const v = s->v;
    if (s->shadowMask)              /* the exact code from the exact state (envApproxKeep) */
    {
        for (int i = 0; i < 3; i++)
            if ((s->shadowMask >> i) & 1)
            {
                envRestore(&v[i]);
                v[i].envRun = 0;
            }
        s->shadowMask = 0;
    }
    const uint32_t now = s->cycles;

    /* pv_clock3's runs count this cycle (a run is cycles the fast path may take: the exact
     * cycle does the same). Sledged, Jungle and Tekno write 94,000-141,000 times a second,
     * nearly every write with a single cycle before it: zeroing the runs here cost each
     * write a run worked out again per voice. */
    for (int i = 0; i < 3; i++)
    {
        if (v[i].waveRun - 1 < RUN_FOREVER - 1)
            v[i].waveRun--;
        if (v[i].envRun - 1 < RUN_FOREVER - 1)
            v[i].envRun--;
    }
    waveClock(&v[0], is6581);
    waveClock(&v[1], is6581);
    waveClock(&v[2], is6581);
    /* a sleeping envelope sleeps on (envSleep: its counter can't change, envWake counts
     * this cycle; envStep: its counter steps in its cycle) */
    if (!(v[0].stepDir | v[1].stepDir | v[2].stepDir))
    {
        const uint32_t lazy = s->lazyMask;
        if (!(lazy & 1))
            envClock(&v[0]);
        if (!(lazy & 2))
            envClock(&v[1]);
        if (!(lazy & 4))
            envClock(&v[2]);
    }
    else
        envClockLazy(s, now);
    s->cycles = now + 1;

    /* residfp's order: each voice's output sees the voice before it after its output */
    wave[0] = (uint16_t)waveOutput(&v[0], v[2].acc, is6581);
    wave[1] = (uint16_t)waveOutput(&v[1], v[0].acc, is6581);
    wave[2] = (uint16_t)waveOutput(&v[2], v[1].acc, is6581);
    env[0] = v[0].counter;
    env[1] = v[1].counter;
    env[2] = v[2].counter;

    if (--s->nextVoiceSync == 0)
    {
        voiceSync(s, 1);            /* an accumulator reset: the runs unknown */
        v[0].waveRun = v[1].waveRun = v[2].waveRun = 0;
    }
}
