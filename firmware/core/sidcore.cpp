/*
 * picosid-grue: the SID core without the filter (milestone 1).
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

#include "sidcore.h"

#include <cmath>
#include <limits>

#include "Dac.h"
#include "WaveformCalculator.h"

namespace picosid
{

using namespace reSIDfp;

namespace
{

const float envDAC8580[256] =
{
#include "envdac8580.inc"
};

// as in reSIDfp's SID.cpp
constexpr unsigned int ENV_DAC_BITS = 8;
constexpr unsigned int OSC_DAC_BITS = 12;
constexpr unsigned int OFFSET_6581 = 0x380;
constexpr int BUS_TTL_6581 = 0x01d00;
constexpr int BUS_TTL_8580 = 0xa2000;

// Milestone 1 mixer, not from the model: the DC each voice adds at the mixer (what makes
// volume-register digis audible), as a fraction of one voice's peak output. The 6581's is
// large, the 8580's small. The filter work replaces this with residfp's voice DC.
constexpr float VOICE_DC_6581 = 0.15f;
constexpr float VOICE_DC_8580 = 0.01f;

} // namespace

SidCore::SidCore()
{
    voice[0].setOtherVoices(voice[2], voice[1]);
    voice[1].setOtherVoices(voice[0], voice[2]);
    voice[2].setOtherVoices(voice[1], voice[0]);

    setChipModel(MOS6581);
    reset();
}

void SidCore::setChipModel(ChipModel newModel)
{
    model = newModel;
    const bool is6581 = model == MOS6581;
    modelTTL = is6581 ? BUS_TTL_6581 : BUS_TTL_8580;

    // waveform tables (AVERAGE combined waveforms, reSIDfp's default)
    rc_matrix_t wavetables = WaveformCalculator::getInstance()->getWaveTable();
    rc_matrix_t pulldowntables = WaveformCalculator::getInstance()->buildPulldownTable(model, AVERAGE);

    // envelope DAC
    {
        Dac dacBuilder(ENV_DAC_BITS);
        dacBuilder.kinkedDac(model, 1.0);
        for (unsigned int i = 0; i < (1 << ENV_DAC_BITS); i++)
            envDAC[i] = static_cast<float>(dacBuilder.getOutput(i));
        if (!is6581)
        {
            const float top = envDAC[255];
            for (int i = 0; i < 256; i++)
                envDAC[i] = envDAC8580[i] * top;
        }
    }

    // oscillator DAC, with the 6581's saturation cubic (reSIDfp's default)
    {
        Dac dacBuilder(OSC_DAC_BITS);
        dacBuilder.kinkedDac(model, 1.0);
        const double offset = dacBuilder.getOutput(is6581 ? OFFSET_6581 : 0x800, is6581);
        for (unsigned int i = 0; i < (1 << OSC_DAC_BITS); i++)
            oscDAC[i] = static_cast<float>(dacBuilder.getOutput(i, is6581) - offset);
    }

    for (int i = 0; i < 3; i++)
    {
        voice[i].setEnvDAC(envDAC);
        voice[i].setWavDAC(oscDAC);
        voice[i].wave()->setModel(is6581);
        voice[i].wave()->setWaveformModels(wavetables);
        voice[i].wave()->setPulldownModels(pulldowntables);
    }

    // mixer normalization: one voice's peak output
    float peak = 0.f;
    for (float v : oscDAC)
        peak = std::fmax(peak, std::fabs(v));
    peak *= envDAC[255];
    voiceDC = (is6581 ? VOICE_DC_6581 : VOICE_DC_8580) * peak;
    mixNorm = 1.f / (3.f * (peak + voiceDC));

    updateMix();
}

// cheap: runs on every $18 write (volume digis write it thousands of times a second)
void SidCore::updateMix()
{
    mixScale = mixNorm * static_cast<float>(modeVol & 0x0f) * (1.f / 15.f);
    voice3off = (modeVol & 0x80) != 0;
}

void SidCore::reset()
{
    for (int i = 0; i < 3; i++)
        voice[i].reset();

    modeVol = 0;
    updateMix();
    busValue = 0;
    busValueTtl = 0;
    voiceSync(false);
}

void SidCore::voiceSync(bool sync)
{
    if (sync)
    {
        for (int i = 0; i < 3; i++)
            voice[i].wave()->synchronize();
    }

    nextVoiceSync = std::numeric_limits<int>::max();

    for (int i = 0; i < 3; i++)
    {
        WaveformGenerator* const wave = voice[i].wave();
        const unsigned int freq = wave->readFreq();

        if (wave->readTest() || freq == 0 || !wave->readFollowingVoiceSync())
            continue;

        const unsigned int accumulator = wave->readAccumulator();
        const unsigned int thisVoiceSync = ((0x7fffff - accumulator) & 0xffffff) / freq + 1;

        if (thisVoiceSync < static_cast<unsigned int>(nextVoiceSync))
            nextVoiceSync = static_cast<int>(thisVoiceSync);
    }
}

void SidCore::write(int reg, uint8_t value)
{
    busValue = value;
    busValueTtl = modelTTL;

    if (reg <= 0x14)
    {
        Voice& v = voice[reg / 7];
        switch (reg % 7)
        {
        case 0: v.wave()->writeFREQ_LO(value); break;
        case 1: v.wave()->writeFREQ_HI(value); break;
        case 2: v.wave()->writePW_LO(value); break;
        case 3: v.wave()->writePW_HI(value); break;
        case 4: v.writeCONTROL_REG(value); break;
        case 5: v.envelope()->writeATTACK_DECAY(value); break;
        case 6: v.envelope()->writeSUSTAIN_RELEASE(value); break;
        }
    }
    else if (reg == 0x18)
    {
        modeVol = value;
        updateMix();
    }
    // $15-$17 (cutoff, resonance, routing): no filter yet

    voiceSync(false);
}

void SidCore::setVoiceDACs(const float* osc, const float* env)
{
    for (int i = 0; i < 4096; i++)
        oscDAC[i] = osc[i];
    for (int i = 0; i < 256; i++)
        envDAC[i] = env[i];
}

uint8_t SidCore::read(int reg)
{
    switch (reg)
    {
    case 0x19: // POT X: no paddles yet, an open input reads $FF
    case 0x1a:
        busValue = 0xff;
        busValueTtl = modelTTL;
        break;
    case 0x1b:
        busValue = osc3();
        busValueTtl = modelTTL;
        break;
    case 0x1c:
        busValue = env3();
        busValueTtl = modelTTL;
        break;
    default:
        // write-only or unused register: the bus value discharges faster
        busValueTtl /= 2;
        break;
    }
    return busValue;
}

} // namespace picosid
