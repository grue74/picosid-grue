/*
 * picosid-grue: the flat C voices (pvoice.c) behind SidCore's voice interface, for the
 * benches: write() and clockVoices() with the same Q15 output (waveform DAC x envelope
 * DAC, rounded half away from zero).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_PVCORE_H
#define PICOSID_PVCORE_H

#include <cstdint>

#include "WaveformCalculator.h"
#include "pvoice.h"

namespace picosid
{

class PvCore
{
public:
    /// osc (4096) and env (256): the DAC tables, as SidCore's (setVoiceDACs)
    PvCore(const float* osc, const float* env) : oscDAC(osc), envDAC(env)
    {
        waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
        pulldowns = reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581,
                                                                     reSIDfp::AVERAGE);
        pv_init(&pv, 1, (*waves)[0], (*pulldowns)[0]);
    }

    void write(int reg, uint8_t value) { pv_write(&pv, reg, value); }

    inline void clockVoices(int32_t v[3], uint8_t env[3])
    {
        uint16_t w[3];
        pv_clock(&pv, w, env);
        for (int i = 0; i < 3; i++)
        {
            const float x = oscDAC[w[i]] * envDAC[env[i]] * 32768.f;
            v[i] = static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
        }
    }

    pv_sid pv;

private:
    rc_matrix_t waves, pulldowns;
    const float* oscDAC;
    const float* envDAC;
};

} // namespace picosid

#endif
