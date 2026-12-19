/*
 * picosid-grue: core 0's side of the firmware, shared by the board and the host checks.
 *
 * One bus word per Φ2 cycle. A write is applied at its cycle (the cycles before it are
 * clocked first), then its own cycle counts. The voices run 3 cycles at a time (pv_clock3)
 * when no write falls in between, else one by one. Every frameLen cycles (the filter's
 * rateDiv) make a frame: the voices' sums and the envelopes of its last cycle, for the
 * filter on core 1. The filter's register writes go to the sink in order with the frames.
 *
 * Sink: frame(const int32_t v[3], const uint8_t env[3]), write(int reg, uint8_t value) (the
 * filter's registers), config(int reg, uint8_t value) ($D41D-$D41F), reset().
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_SIDPIPE_H
#define PICOSID_SIDPIPE_H

#include <cstdint>

#include "pvoice.h"
#include "sidregs.h"

namespace picosid
{

/// the bus word's bits (the PD-SID's GPIOs)
constexpr uint32_t BUS_CS = 1u << 13;
constexpr uint32_t BUS_RW = 1u << 16;
constexpr uint32_t BUS_RES = 1u << 17;
constexpr int BUS_ADDR_SHIFT = 21;

/// Packed bus words (the PIO counts idle cycles, core/buspio.h): pins 0-25 as sampled, and
/// in bits 26-31 the PIO's down-counter: 31 - the idle Φ2 cycles (no /CS) before this one
/// (0-31 of them); or PACK_IDLE32 for a word that stands for 32 idle cycles (its pins are
/// the 32nd cycle's, /CS high).
constexpr int PACK_SHIFT = 26;
constexpr uint32_t PACK_PINS = (1u << PACK_SHIFT) - 1;
constexpr uint32_t PACK_IDLE32 = 63;

/// an idle bus cycle, and a write, as bus words
constexpr uint32_t busIdle() { return BUS_CS | BUS_RW | BUS_RES; }
constexpr uint32_t busWrite(int reg, uint8_t value)
{
    return BUS_RES | (static_cast<uint32_t>(reg) << BUS_ADDR_SHIFT) | value;
}

/// Float = false (the board): frames carry the waveform DAC outputs (Q15 integers, no
/// envelope) summed over the frame, for pf6581_clock_sum. Float = true: the voices' Q15
/// outputs with the envelope (as residfp), summed, for pf6581_clock_avg (the reference).
template <class Sink, bool Float = false>
struct VoicePipe
{
    pv_sid pv;
    Sink* sink = nullptr;
    volatile uint8_t* muteFlag = nullptr;   // set: the output is muted (cleared by SID writes)
    SidRegs* regs = nullptr;        ///< the read path's register file, if reads are served
    const float* oscDAC = nullptr;  ///< the profile's voice DACs
    const float* envDAC = nullptr;
    int32_t oscQ[4096];             ///< round(oscDAC * 32768)
    int32_t acc[3] = {0, 0, 0};     ///< the frame being built
    int frameLen = 3;               ///< SID cycles per frame (the filter's rateDiv)
    int fcount = 0;                 ///< its cycles so far
    int pending = 0;                ///< cycles not clocked yet
#ifdef SIDPIPE_COUNT
    uint64_t cycles3 = 0, cycles1 = 0;  ///< cycles clocked by pv_clock3 / pv_clock
    uint64_t fastParts = 0;             ///< pv_clock3's fast voice parts (6 per call at best)
#endif

    void init(Sink* s, const float* osc, const float* env, const int16_t* waves,
              const int16_t* pulldowns, int len, bool is6581 = true)
    {
        sink = s;
        oscDAC = osc;
        envDAC = env;
        frameLen = len;
        for (int i = 0; i < 4096; i++)
        {
            const float x = osc[i] * 32768.f;
            oscQ[i] = static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
        }
        pv_init(&pv, is6581 ? 1 : 0, waves, pulldowns);
        acc[0] = acc[1] = acc[2] = 0;
        fcount = pending = 0;
    }

    /// a profile switch: its voice DACs and pulldowns, the voices and the frame as they are.
    /// beginTables, then refreshTables until it says done (in pieces: the bus loop can't
    /// stop for the whole table), or setTables at once.
    void beginTables(const float* osc, const float* env, const int16_t* pulldowns,
                     bool is6581)
    {
        oscDAC = osc;
        envDAC = env;
        pv_set_model(&pv, is6581 ? 1 : 0, pulldowns);
        refreshPos = 0;
    }
    bool refreshTables(int n)
    {
        for (; n > 0 && refreshPos < 4096; n--, refreshPos++)
        {
            const float x = oscDAC[refreshPos] * 32768.f;
            oscQ[refreshPos] = static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
        }
        return refreshPos >= 4096;
    }
    /// lets go of the pulldown tables (a profile build needs their memory): combined
    /// waveforms play as plain ones until beginTables brings new ones
    void dropPulldowns() { pv_set_pulldowns(&pv, nullptr); }
    void setTables(const float* osc, const float* env, const int16_t* pulldowns)
    {
        beginTables(osc, env, pulldowns, pv.is6581 != 0);    // the same model
        refreshTables(4096);
    }
    int refreshPos = 4096;

    inline int32_t value(uint16_t w, uint8_t e) const
    {
        if (!Float)
            return oscQ[w];
        const float x = oscDAC[w] * envDAC[e] * 32768.f;
        return static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
    }

    inline void counted(int n, const uint8_t env[3])
    {
        fcount += n;
        if (fcount == frameLen)
        {
            sink->frame(acc, env);
            acc[0] = acc[1] = acc[2] = 0;
            fcount = 0;
        }
    }

    void clockOne()
    {
        uint16_t w[3];
        uint8_t e[3];
        pv_clock(&pv, w, e);
#ifdef SIDPIPE_COUNT
        cycles1++;
#endif
        for (int i = 0; i < 3; i++)
            acc[i] += value(w[i], e[i]);
        counted(1, e);
    }

    void clock3()
    {
        uint16_t w[3][3];
        uint8_t e[3][3];
#ifdef SIDPIPE_COUNT
        fastParts += pv_clock3(&pv, w, e);
        cycles3 += 3;
#else
        pv_clock3(&pv, w, e);
#endif
        // a batch may cross a frame's end: each cycle counts on its own (frames stay on
        // absolute cycles, batches start from the last write)
        if (fcount + 3 <= frameLen)
        {
            for (int i = 0; i < 3; i++)
                acc[i] += value(w[0][i], e[0][i]) + value(w[1][i], e[1][i]) + value(w[2][i], e[2][i]);
            counted(3, e[2]);
        }
        else
        {
            for (int k = 0; k < 3; k++)
            {
                for (int i = 0; i < 3; i++)
                    acc[i] += value(w[k][i], e[k][i]);
                counted(1, e[k]);
            }
        }
    }

    void clockPending()
    {
        while (pending > 0)
        {
            if (pending >= 3)
            {
                clock3();
                pending -= 3;
            }
            else
            {
                clockOne();
                pending--;
            }
        }
    }

    /// one bus word = one Φ2 cycle: a write is applied, then its cycle counts
    inline void word(uint32_t w)
    {
        if (!(w & BUS_CS) && !(w & BUS_RW))
        {
            clockPending();
            const int reg = (w >> BUS_ADDR_SHIFT) & 31;
            const uint8_t value = static_cast<uint8_t>(w);
            pv_write(&pv, reg, value);
            if (regs)
                regs->write(value);
            if (reg >= 0x15 && reg <= 0x18)
                sink->write(reg, value);
            else if (reg >= 0x1d)
                sink->config(reg, value);   // the configuration protocol (sidconfig.h)
            // a muted output (command $09) comes back with any SID write: the C64 runs again,
            // whether or not the one who muted it unmutes
            if (reg < 0x1d && muteFlag && *muteFlag)
                *muteFlag = 0;
        }
        else if (!(w & BUS_CS) && regs)
            regs->read((w >> BUS_ADDR_SHIFT) & 31);     // served already: its effects now
        if (++pending == 3)
            clockPending();
    }

    /// n idle cycles: clocked 3 at a time, the rest (0-2) left pending
    inline void idle(uint32_t n)
    {
        pending += static_cast<int>(n);
        while (pending >= 3)
        {
            clock3();
            pending -= 3;
        }
    }

    /// a packed word (see PACK_SHIFT)
    inline void packed(uint32_t w)
    {
        const uint32_t x = w >> PACK_SHIFT;
        if (x == PACK_IDLE32)
        {
            idle(32);
            if (regs)
                regs->age(32);
        }
        else
        {
            idle(31 - x);
            // the bus value fades over the idle cycles, then this access sets or reads it
            // (residfp: the TTL ages each cycle, the access comes after)
            if (regs)
                regs->age(static_cast<int32_t>(31 - x) + 1);
            word(w & PACK_PINS);
        }
        // voice 3 as of the last clocked cycle (up to a batch or 32 idle cycles behind)
        if (regs)
            regs->voice3(pv_osc3(&pv), pv_env3(&pv));
    }

    void reset()
    {
        pv_reset(&pv);
        if (regs)
            regs->init(regs->modelTTL == SidRegs::TTL_6581);   // the bus value gone
        acc[0] = acc[1] = acc[2] = 0;
        fcount = pending = 0;
        sink->reset();
    }
};

/// Feeds a dump (VICE's deltas) as bus words: one idle word first (the first delta counts
/// from reset), then for each write delta - 1 idle words and the write. The cycles clocked
/// before each write then equal the dump's, as the filter bench clocks them.
template <class Pipe, class WriteT>
void feedDump(Pipe& pipe, const WriteT* w, size_t n)
{
    pipe.word(busIdle());
    for (size_t i = 0; i < n; i++)
    {
        for (uint32_t c = 1; c < w[i].delta; c++)
            pipe.word(busIdle());
        pipe.word(busWrite(w[i].reg, w[i].value));
    }
}

/// The same dump as packed words, as the PIO program sends them (one idle word first, as
/// feedDump). to(w) gets each word.
template <class WriteT, class To>
void packDump(const WriteT* w, size_t n, To to)
{
    uint32_t idleRun = 0;               // idle cycles since the last word
    auto idleCycle = [&]() {
        if (++idleRun == 32)
        {
            to((PACK_IDLE32 << PACK_SHIFT) | busIdle());
            idleRun = 0;
        }
    };
    idleCycle();
    for (size_t i = 0; i < n; i++)
    {
        for (uint32_t c = 1; c < w[i].delta; c++)
            idleCycle();
        to(((31 - idleRun) << PACK_SHIFT) | busWrite(w[i].reg, w[i].value));
        idleRun = 0;
    }
}

template <class Pipe, class WriteT>
void feedDumpPacked(Pipe& pipe, const WriteT* w, size_t n)
{
    packDump(w, n, [&](uint32_t x) { pipe.packed(x); });
}

} // namespace picosid

#endif
