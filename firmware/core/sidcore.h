/*
 * picosid-grue: the SID core without the filter (milestone 1).
 *
 * A thin layer over residfp-grue's voice classes (Voice, WaveformGenerator,
 * EnvelopeGenerator, Dac, WaveformCalculator), mirroring reSIDfp's SID.cpp for the
 * table setup, register writes and reads, bus value aging and hard-sync scheduling.
 * The filter, external filter and resampler are left out: the mixer is a plain sum
 * with a per-voice DC term, scaled by the master volume.
 *
 * Platform independent: builds for the RP2354 and for the host (WAV renderer).
 *
 * Copyright 2026 Jarkko Lehti
 * Based on reSIDfp's SID.cpp:
 * Copyright 2011-2025 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004 Dag Lem <resid@nimrod.no>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef PICOSID_SIDCORE_H
#define PICOSID_SIDCORE_H

#include <cstdint>

#include "siddefs-fp.h"
#include "residfp/residfp_defs.h"
#include "Voice.h"

namespace picosid
{

class SidCore
{
public:
    SidCore();

    /// Builds the DAC and waveform tables. Slow (floating point, done once).
    void setChipModel(reSIDfp::ChipModel model);
    reSIDfp::ChipModel chipModel() const { return model; }

    /// The waveform (4096) and envelope (256) DAC tables of a chip profile, as residfp
    /// builds them with the profile applied (wave offset, DAC saturation and leakage,
    /// envelope leak). Call after setChipModel.
    void setVoiceDACs(const float* osc, const float* env);

    void reset();
    void write(int reg, uint8_t value);
    uint8_t read(int reg);

    /// Clocks one SID cycle and returns the mixer output (about -1 .. 1).
    inline float clock();

    /// Clocks one SID cycle without the mixer: the voice outputs (waveform DAC x envelope
    /// DAC, Q15, rounded half away from zero) and the envelopes, for the filter.
    inline void clockVoices(int32_t v[3], uint8_t env[3]);

    /// Profiling only: clock just some parts (1 = waveform clock, 2 = envelope clock,
    /// 4 = voice output). Not a valid emulation.
    inline float clockParts(int parts);

    /// For the bus side: the values a read of OSC3/ENV3 returns right now.
    uint8_t osc3() const { return voice[2].wave()->readOSC(); }
    uint8_t env3() const { return voice[2].envelope()->readENV(); }

    /// For the checks: a voice's accumulator, OSC and ENV read values, and envelope counter
    uint32_t accumulator(int i) const { return voice[i].wave()->readAccumulator(); }
    uint8_t oscOf(int i) const { return voice[i].wave()->readOSC(); }
    uint8_t env3Of(int i) const { return voice[i].envelope()->readENV(); }
    const float* oscDACTable() const { return oscDAC; }
    const float* envDACTable() const { return envDAC; }

private:
    void voiceSync(bool sync);
    void updateMix();

    reSIDfp::Voice voice[3];
    float envDAC[256];
    float oscDAC[4096];

    reSIDfp::ChipModel model = reSIDfp::MOS6581;
    int modelTTL = 0;

    uint8_t busValue = 0;
    int busValueTtl = 0;
    int nextVoiceSync = 0;

    // mixer state ($18, voice DC, scaling)
    uint8_t modeVol = 0;
    float voiceDC = 0.f;
    float mixNorm = 0.f;       // 1 / (the mix's full scale)
    float mixScale = 0.f;      // master volume / 15 * normalization
    bool voice3off = false;
};

inline float SidCore::clock()
{
    if (busValueTtl != 0 && --busValueTtl <= 0)
    {
        busValue = 0;
        busValueTtl = 0;
    }

    voice[0].wave()->clock();
    voice[1].wave()->clock();
    voice[2].wave()->clock();
    voice[0].envelope()->clock();
    voice[1].envelope()->clock();
    voice[2].envelope()->clock();

    // output() has side effects (noise writeback, floating DAC), so it is called for
    // every voice on every cycle, as in reSIDfp, even when voice 3 is switched off
    const float v1 = voice[0].output();
    const float v2 = voice[1].output();
    const float v3 = voice[2].output();

    // hard sync after the cycle's output, as in reSIDfp's SID::clock()
    if (--nextVoiceSync == 0)
        voiceSync(true);

    float sum = v1 + v2 + 2.f * voiceDC;
    if (!voice3off)
        sum += v3 + voiceDC;
    return sum * mixScale;
}

inline void SidCore::clockVoices(int32_t v[3], uint8_t env[3])
{
    if (busValueTtl != 0 && --busValueTtl <= 0)
    {
        busValue = 0;
        busValueTtl = 0;
    }

    voice[0].wave()->clock();
    voice[1].wave()->clock();
    voice[2].wave()->clock();
    voice[0].envelope()->clock();
    voice[1].envelope()->clock();
    voice[2].envelope()->clock();

    for (int i = 0; i < 3; i++)
    {
        env[i] = voice[i].envelope()->output();
        const float x = voice[i].output() * 32768.f;
        v[i] = static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
    }

    if (--nextVoiceSync == 0)
        voiceSync(true);
}

inline float SidCore::clockParts(int parts)
{
    float sum = 0.f;
    if (parts & 1)
    {
        voice[0].wave()->clock();
        voice[1].wave()->clock();
        voice[2].wave()->clock();
    }
    if (parts & 2)
    {
        voice[0].envelope()->clock();
        voice[1].envelope()->clock();
        voice[2].envelope()->clock();
    }
    if (parts & 4)
        sum = voice[0].output() + voice[1].output() + voice[2].output();
    return sum;
}

} // namespace picosid

#endif
