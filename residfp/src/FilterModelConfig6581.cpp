/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2026 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2010 Dag Lem
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "FilterModelConfig6581.h"

#include "Integrator6581.h"
#include "OpAmp.h"
#include "Spline.h"

#include <algorithm>
#ifndef RESIDFP_SAMPLED
#include <mutex>
#endif
#ifndef RESIDFP_SAMPLED
#include <thread>
#endif
#include <cmath>
#include <cstdint>
#include <vector>
#include <cstdlib>

#if defined(HAVE_CXX20) && defined(__cpp_lib_jthread)
#  define HAVE_JTHREADS
#endif

namespace reSIDfp
{

/**
 * The 6581's volume steps are not even: measured on two chips (6581 1185 and 6581R4AR 3488,
 * 2027-01-01, every $D418 value; they agree within 0.06 of a step), the step from 7 to 8 is
 * the largest. Strengths of the steps for the op-amp model below; 15 stays 15. The 8580's
 * steps are even.
 */
static const double volumeSteps[16] =
{
    0., 1.113, 2.177, 3.212, 4.258, 5.268, 6.288, 7.270,
    8.618, 9.568, 10.520, 11.441, 12.372, 13.257, 14.138, 15.
};

constexpr unsigned int OPAMP_SIZE = 33;

/**
 * This is the SID 6581 op-amp voltage transfer function, measured on
 * CAP1B/CAP1A on a chip marked MOS 6581R4AR 0687 14.
 * All measured chips have op-amps with output voltages (and thus input
 * voltages) within the range of 0.81V - 10.31V.
 */
constexpr Spline::Point opamp_voltage[OPAMP_SIZE] =
{
  {  0.81, 10.31 },  // Approximate start of actual range
  {  2.40, 10.31 },
  {  2.60, 10.30 },
  {  2.70, 10.29 },
  {  2.80, 10.26 },
  {  2.90, 10.17 },
  {  3.00, 10.04 },
  {  3.10,  9.83 },
  {  3.20,  9.58 },
  {  3.30,  9.32 },
  {  3.50,  8.69 },
  {  3.70,  8.00 },
  {  4.00,  6.89 },
  {  4.40,  5.21 },
  {  4.54,  4.54 },  // Working point (vi = vo)
  {  4.60,  4.19 },
  {  4.80,  3.00 },
  {  4.90,  2.30 },  // Change of curvature
  {  4.95,  2.03 },
  {  5.00,  1.88 },
  {  5.05,  1.77 },
  {  5.10,  1.69 },
  {  5.20,  1.58 },
  {  5.40,  1.44 },
  {  5.60,  1.33 },
  {  5.80,  1.26 },
  {  6.00,  1.21 },
  {  6.40,  1.12 },
  {  7.00,  1.02 },
  {  7.50,  0.97 },
  {  8.50,  0.89 },
  { 10.00,  0.81 },
  { 10.31,  0.81 },  // Approximate end of actual range
};

constexpr double CAPS_OLD    = 2200e-12; // ASSY 326298 uses 2200pF caps
constexpr double CAPS_NEW    =  470e-12; // Standard 470pF caps used on other ASSY
constexpr double CAPS_GALWAY =  330e-12; // Non-standard 330pF caps

std::unique_ptr<FilterModelConfig6581> FilterModelConfig6581::instance(nullptr);

FilterModelConfig6581* FilterModelConfig6581::getInstance()
{
    // A function-local static is initialised exactly once, thread safely
    // (C++11). Not std::call_once: on MinGW it calls through a null pointer
    // in profile-instrumented (PGO) builds.
    static FilterModelConfig6581* const config =
        (instance.reset(new FilterModelConfig6581()), instance.get());

    return config;
}

bool FilterModelConfig6581::deferTables = false;

void FilterModelConfig6581::setFilterRange(double adjustment)
{
    // clamp into allowed range
#ifdef HAVE_CXX17
     adjustment = std::clamp(adjustment, 0.0, 1.0);
#else
     adjustment = std::max(std::min(adjustment, 1.0), 0.);
#endif

     // Get the new uCox value, in the range [1,40]
     const double new_uCox = (1. + 39. * adjustment) * 1e-6;

    // Ignore small changes
    if (std::abs(uCox - new_uCox) < 1e-12)
        return;

    uCox = new_uCox;
    updateParams();
}

void FilterModelConfig6581::setCaps(CapsType type)
{
    if (m_capsType == type)
        return;

    m_capsType = type;
    updateParams();
}

void FilterModelConfig6581::updateParams()
{
    calcCurrFactorCoeff();
    vcr_mult = uCox;
    {
        // effective capacitor: the caps type scales the current factor by
        // 470 pF / C
        const double cEff = m_capsType == CAPS2200 ? CAPS_OLD
            : (m_capsType == CAPS330 ? CAPS_GALWAY : CAPS_NEW);
        // integrator current raw -> amperes: C * dq / (2^14 * N16 * 1 us);
        // over uCox * W/L(load) * head, times N16 -> normalized: N16 cancels
        loadK = cEff / (16384. * 1.0e-6 * uCox * 2.16);
    }

    switch (m_capsType)
    {
    case CAPS2200: {
        constexpr double caps_mult = CAPS_NEW/CAPS_OLD;
        currFactorCoeff *= caps_mult;
        vcr_mult *= caps_mult;
        break;
    }
    case CAPS470:
        // keep parameters unchanged
        break;
    case CAPS330: {
        constexpr double caps_mult = CAPS_NEW/CAPS_GALWAY;
        currFactorCoeff *= caps_mult;
        vcr_mult *= caps_mult;
        break;
    }
    }
}

/*
 * The filter summer's op-amp with its own working point (2026-12-02). The
 * opamp_voltage curve was measured on an integrator; the summer's op-amp is
 * only assumed to be the same. Moving its curve lower (x - shift for the
 * inner points; end points kept) moves the voltage the summer balances at,
 * relative to the voices' DC: then silent voices routed into the filter
 * pull Vlp and cost gain, as a real 6581R4AR shows (voicedc test: two
 * silent routed voices -3.6 dB, at the waveform top -15.8 dB). Volts,
 * setSummerShift (0 = reSIDfp). Per config (summerShiftVolts): the shared
 * one, or a chip's own (a SID with its own chip profile).
 */
static std::vector<Spline::Point> summerOpampPoints(std::vector<Spline::Point> pts, double shift)
{
    if (shift == 0.)
        return pts;
    const size_t n = pts.size();
    const double x0 = pts[0].x;
    const double xN = pts[n - 1].x;
    for (size_t i = 1; i + 1 < n; i++)
    {
        double x = pts[i].x - shift;
        const double lo = pts[i - 1].x + 1e-3;
        const double hi = xN - 1e-3 * static_cast<double>(n - 1 - i);
        if (x < lo) x = lo;
        if (x > hi) x = hi;
        if (x < x0) x = x0;
        pts[i].x = x;
    }
    return pts;
}

FilterModelConfig6581::FilterModelConfig6581() :
    FilterModelConfig(
        1.5,                    // voice voltage range FIXME should theoretically be ~3,571V
        CAPS_NEW,               // capacitor value
        12. * VOLTAGE_SKEW,     // Vdd
        1.31,                   // Vth
        20e-6,                  // uCox
        opamp_voltage,
        OPAMP_SIZE
    ),
    WL_vcr(9.0 / 1.0),
    WL_snake(1.0 / 115.0),
    dac_zero(7.15),
    dac_scale(2.63),
    dac(DAC_BITS),
    dacRatio(2.20),
    resonanceStrength(1.0),
    opampGain(1.0),
    volumeDiv(12.0),
    followerKR(0.0),
    followerGamma(0.0),
    loadTable(SAMPLED_SHIFT ? 0 : 2 << 16),
    loadK(0.0),
    opampPoints(std::begin(opamp_voltage), std::end(opamp_voltage)),
    m_capsType(CAPS470)
{
    // the per-cycle code reads the voice DC tables directly (buildVoiceDC
    // fills them) and scales a mixer voice by VF_TR_RATIO
    voiceDCTable = voiceDC;
    mixerVoiceDCTable = voiceDCMixer;
    mixerVoiceScale = static_cast<float>(VF_TR_RATIO);

    updateParams();

    dac.kinkedDac(MOS6581);

    {
        Dac envDac(8);
        envDac.kinkedDac(MOS6581);
        for(int i=0; i<256; i++)
        {
            voiceEnvOut[i] = envDac.getOutput(i);
        }
        buildVoiceDC();
    }

    // Create lookup tables for gains / summers.

    //
    // We spawn six threads to calculate these tables in parallel
    //
    auto filterSummer = [this]
    {
        OpAmp opampModel(
            summerOpampPoints(std::vector<Spline::Point>(
                std::begin(opamp_voltage),
                std::end(opamp_voltage)), summerShiftVolts),
            Vddt,
            vmin,
            vmax);

        buildSummerTable(opampModel);
    };

    auto filterMixer = [this]
    {
        OpAmp opampModel(
            std::vector<Spline::Point>(
                std::begin(opamp_voltage),
                std::end(opamp_voltage)),
            Vddt,
            vmin,
            vmax);

        buildMixerTable(opampModel, 8.0 / (6.0 * VF_TR_RATIO));
    };

    auto filterGain = [this]
    {
        OpAmp opampModel(
            std::vector<Spline::Point>(
                std::begin(opamp_voltage),
                std::end(opamp_voltage)),
            Vddt,
            vmin,
            vmax);

        buildVolumeTable(opampModel, 12.0, volumeSteps);
    };

    auto filterResonance = [this]
    {
        OpAmp opampModel(
            std::vector<Spline::Point>(
                std::begin(opamp_voltage),
                std::end(opamp_voltage)),
            Vddt,
            vmin,
            vmax);

        // build temp n table
        double resonance_n[16];
        for (int n8 = 0; n8 < 16; n8++)
        {
            resonance_n[n8] = (~n8 & 0xf) / 8.0;
        }

        buildResonanceTable(opampModel, resonance_n);
    };

    auto filterVcrVg = [this]
    {
        const double nVddt = N16 * (Vddt - vmin);

        for (unsigned int i = 0; i < (SAMPLED_SHIFT ? 0u : 1u << 16); i++)
        {
            // The table index is right-shifted 16 times in order to fit in
            // 16 bits; the argument to sqrt is thus multiplied by (1 << 16).
            vcr_nVg[i] = to_uint16(nVddt - std::sqrt(static_cast<double>(i << 16)));
        }
    };

    auto filterVcrIds = [this]
    {
        //  EKV model:
        //
        //  Ids = Is * (if - ir)
        //  Is = (2 * u*Cox * Ut^2)/k * W/L
        //  if = ln^2(1 + e^((k*(Vg - Vt) - Vs)/(2*Ut))
        //  ir = ln^2(1 + e^((k*(Vg - Vt) - Vd)/(2*Ut))

        // moderate inversion characteristic current
        // will be multiplied by uCox later
        const double Is = (2. * Ut * Ut) * WL_vcr;

        // Normalized current factor for 1 cycle at 1MHz.
        const double N15 = norm * INT16_MAX;
        const double n_Is = N15 * 1.0e-6 / C * Is;

        // kVgt_Vx = k*(Vg - Vt) - Vx
        // I.e. if k != 1.0, Vg must be scaled accordingly.
        const double  r_N16_2Ut = 1.0 / (N16 * 2.0 * Ut);
        for (int k = 0; k < sampledLen(1 << 16); k++)
        {
            const int kVgt_Vx = sampledIndex(k, 1 << 16) + INT16_MIN;
            RESIDFP_PROGRESS();
            const double log_term = std::log1p(std::exp(kVgt_Vx * r_N16_2Ut));
            // Scaled by m*2^15
            vcr_n_Ids_term[k] = n_Is * log_term * log_term;
        }
    };

#if defined(RESIDFP_SAMPLED)
    using sidThread = SequentialThread;
#elif defined(HAVE_JTHREADS)
    using sidThread = std::jthread;
#else
    using sidThread = std::thread;
#endif

    if (deferTables)
    {
        // the op-amp tables come in buildTables(), after the settings
        sidThread thdVcrVg(filterVcrVg);
        sidThread thdVcrIds(filterVcrIds);
#ifndef HAVE_JTHREADS
        thdVcrVg.join();
        thdVcrIds.join();
#endif
        return;
    }

    sidThread thdSummer(filterSummer);
    sidThread thdMixer(filterMixer);
    sidThread thdGain(filterGain);
    sidThread thdResonance(filterResonance);
    sidThread thdVcrVg(filterVcrVg);
    sidThread thdVcrIds(filterVcrIds);

#ifndef HAVE_JTHREADS
    thdSummer.join();
    thdMixer.join();
    thdGain.join();
    thdResonance.join();
    thdVcrVg.join();
    thdVcrIds.join();
#endif

    buildLoadTables();
}

void FilterModelConfig6581::buildTables()
{
    buildOpampRev(opampPoints.data(), static_cast<int>(opampPoints.size()));
    {
        OpAmp opampModel(summerOpampPoints(opampPoints, summerShiftVolts), Vddt, vmin, vmax);
        buildSummerTable(opampModel);
    }
    {
        OpAmp opampModel(opampPoints, Vddt, vmin, vmax);
        buildMixerTable(opampModel, 8.0 / (6.0 * VF_TR_RATIO));
    }
    buildVolume();
    buildResonance();
    buildLoadTables();
}

void FilterModelConfig6581::buildLoadTables()
{
    if (SAMPLED_SHIFT)
        return;     // the residfp filter's own (op-amp load): not exported
    Spline curve(opampPoints);
    const double x0 = opampPoints.front().x;
    const double x1 = opampPoints.back().x;
    for (int i = 0; i < (1 << 16); i++)
    {
        const double vo = vmin + i / N16;
        double head = Vddt - vo;
        if (head < 0.25) head = 0.25;
        loadTable[2 * i] = static_cast<float>(1. / head);
        // the curve falls: find vx with f(vx) = vo
        double lo = x0, hi = x1;
        for (int it = 0; it < 40; it++)
        {
            const double m = 0.5 * (lo + hi);
            if (curve.evaluate(m).x > vo) lo = m; else hi = m;
        }
        loadTable[2 * i + 1] = static_cast<float>(std::fabs(curve.evaluate(0.5 * (lo + hi)).y));
    }
}

void FilterModelConfig6581::setDacRatio(double ratio)
{
    if (ratio < 1.5) ratio = 1.5;
    if (ratio > 3.0) ratio = 3.0;
    if (std::abs(ratio - dacRatio) < 1e-9)
        return;
    dacRatio = ratio;
    dac.kinkedDac(MOS6581, 1.0, ratio);
}

void FilterModelConfig6581::setDacSlope(double slope)
{
    if (slope < 0.25) slope = 0.25;
    if (slope > 4.0) slope = 4.0;
    dac_scale = 2.63 * slope;
}

void FilterModelConfig6581::buildResonance()
{
    OpAmp opampModel(opampPoints, Vddt, vmin, vmax);

    double resonance_n[16];
    for (int n8 = 0; n8 < 16; n8++)
    {
        resonance_n[n8] = ((~n8 & 0xf) / 8.0) / resonanceStrength;
    }

    buildResonanceTable(opampModel, resonance_n);
}

void FilterModelConfig6581::setResonanceStrength(double strength)
{
    if (strength < 0.25) strength = 0.25;
    if (strength > 4.0) strength = 4.0;
    if (std::abs(strength - resonanceStrength) < 1e-9)
        return;
    resonanceStrength = strength;
    if (!deferTables)
        buildResonance();
}

void FilterModelConfig6581::buildVolume()
{
    OpAmp opampModel(opampPoints, Vddt, vmin, vmax);
    buildVolumeTable(opampModel, volumeDiv, volumeSteps);
    if (followerKR <= 0.)
        return;

    // NMOS source follower, saturated (drain at VDD):
    //   vo / Rext = k/2 * (vi - vo - Vt(vo))^2,  Vt(vo) = Vth + gamma*(sqrt(2phi + vo) - sqrt(2phi))
    const double a = followerKR / 2.;
    const double phi2 = 0.6;
    const double sphi = std::sqrt(phi2);
    auto follow = [&](double vi)
    {
        double lo = 0., hi = vi > 0. ? vi : 0.;
        for (int it = 0; it < 48; it++)
        {
            const double vo = 0.5 * (lo + hi);
            const double ov = vi - vo - (Vth + followerGamma * (std::sqrt(phi2 + vo) - sphi));
            const double h = (ov > 0. ? a * ov * ov : 0.) - vo;
            if (h > 0.) lo = vo; else hi = vo;
        }
        return 0.5 * (lo + hi);
    };
    const double wp = 4.54;     // op-amp working point (vi = vo), see setOpampGain
    const double shift = wp - follow(wp);
    auto mapped = [&](int i)
    {
        double v = follow(vmin + i / N16) + shift;
        if (v < vmin) v = vmin;
        if (v > vmax) v = vmax;
        return getNormalizedValue(v);
    };
    if (SAMPLED_SHIFT)
    {
        // each kept entry on its own (no 64K map)
        for (int i = 0; i < 16 * sampledLen(1 << 16); i++)
        {
            RESIDFP_PROGRESS();
            volume[i] = mapped(volume[i]);
        }
        return;
    }
    std::vector<uint16_t> map(1 << 16);
    for (int i = 0; i < (1 << 16); i++)
        map[i] = mapped(i);
    for (int i = 0; i < 16 * (1 << 16); i++)
        volume[i] = map[volume[i]];
}

void FilterModelConfig6581::setOutputStage(double div, double kR, double gamma)
{
    if (div < 4.) div = 4.;
    if (div > 20.) div = 20.;
    if (kR < 0.) kR = 0.;
    if (kR > 20.) kR = 20.;
    if (gamma < 0.) gamma = 0.;
    if (gamma > 3.) gamma = 3.;
    if (std::abs(div - volumeDiv) < 1e-9 && std::abs(kR - followerKR) < 1e-9
        && std::abs(gamma - followerGamma) < 1e-9)
        return;
    volumeDiv = div;
    followerKR = kR;
    followerGamma = gamma;
    if (!deferTables)
        buildVolume();
}

void FilterModelConfig6581::buildVoiceDC()
{
    const char* e = std::getenv("RESIDFP_EXP_DC_FILTER_ONLY");
    dcFilterOnly = e && e[0] == '1';
    for (int i = 0; i < 256; i++)
    {
        voiceDC[i] = (5. + voiceDCOffset) * VOLTAGE_SKEW + (0.2143 * voiceEnvOut[i]);
        voiceDCMixer[i] = dcFilterOnly ? 5. * VOLTAGE_SKEW + (0.2143 * voiceEnvOut[i]) : voiceDC[i];
    }
}

void FilterModelConfig6581::setVoiceDC(double offset)
{
    if (offset < -2.) offset = -2.;
    if (offset > 2.) offset = 2.;
    if (std::abs(offset - voiceDCOffset) < 1e-9)
        return;
    voiceDCOffset = offset;
    buildVoiceDC();
}

void FilterModelConfig6581::setSummerShift(double volts)
{
    if (volts < -1.) volts = -1.;
    if (volts > 1.) volts = 1.;
    if (std::abs(volts - summerShiftVolts) < 1e-9)
        return;
    summerShiftVolts = volts;
    if (deferTables)
        return;
    OpAmp opampModel(summerOpampPoints(opampPoints, summerShiftVolts), Vddt, vmin, vmax);
    buildSummerTable(opampModel);
}

void FilterModelConfig6581::setVoiceRange(double scale)
{
    if (scale < 0.25) scale = 0.25;
    if (scale > 4.0) scale = 4.0;
    voice_voltage_range = voice_voltage_range_nominal * scale;
}

void FilterModelConfig6581::setOpampGain(double gain)
{
    if (gain < 0.25) gain = 0.25;
    if (gain > 4.0) gain = 4.0;
    if (std::abs(gain - opampGain) < 1e-9)
        return;
    opampGain = gain;

    // Reshape the curve around the working point (vi = vo). The end points
    // stay, so the normalization of all other values doesn't change.
    const double wp = 4.54;
    const double x0 = opamp_voltage[0].x;
    const double xN = opamp_voltage[OPAMP_SIZE - 1].x;
    std::vector<Spline::Point> pts(std::begin(opamp_voltage), std::end(opamp_voltage));
    for (unsigned int i = 1; i + 1 < OPAMP_SIZE; i++)
    {
        double x = wp + (opamp_voltage[i].x - wp) / gain;
        const double lo = pts[i - 1].x + 1e-3;
        const double hi = xN - 1e-3 * (OPAMP_SIZE - 1 - i);
        if (x < lo) x = lo;
        if (x > hi) x = hi;
        if (x < x0) x = x0;
        pts[i].x = x;
    }
    opampPoints = pts;
    if (deferTables)
        return;

    buildOpampRev(opampPoints.data(), static_cast<int>(opampPoints.size()));

    auto filterSummer = [this]
    {
        OpAmp opampModel(summerOpampPoints(opampPoints, summerShiftVolts), Vddt, vmin, vmax);
        buildSummerTable(opampModel);
    };
    auto filterMixer = [this]
    {
        OpAmp opampModel(opampPoints, Vddt, vmin, vmax);
        buildMixerTable(opampModel, 8.0 / (6.0 * VF_TR_RATIO));
    };
    auto filterGain = [this] { buildVolume(); };
    auto filterResonance = [this] { buildResonance(); };

#ifdef RESIDFP_SAMPLED
    using sidThread = SequentialThread;
#else
    using sidThread = std::thread;
#endif
    sidThread t1(filterSummer);
    sidThread t2(filterMixer);
    sidThread t3(filterGain);
    sidThread t4(filterResonance);
    t1.join();
    t2.join();
    t3.join();
    t4.join();

    buildLoadTables();
}

uint16_t* FilterModelConfig6581::getDAC(double adjustment, const double* shape, int shapeKnots) const
{
    const double new_dac_zero = getDacZero(adjustment);

    uint16_t* f0_dac = new uint16_t[1 << DAC_BITS];

    // keep Vw inside the table range and below Vddt (the VCR must stay on)
    const double vLow = vmin;
    const double vHigh = std::min(vmax, Vddt - 0.05);

    for (unsigned int i = 0; i < (1 << DAC_BITS); i++)
    {
        const double fcd = dac.getOutput(i);
        double v = new_dac_zero + fcd * dac_scale;
        if (shape != nullptr && shapeKnots > 1)
        {
            // user curve shape: voltage offsets at evenly spaced FC values,
            // linear in between (the DAC kinks stay as they are)
            const double x = static_cast<double>(i) * (shapeKnots - 1) / ((1 << DAC_BITS) - 1);
            int k = static_cast<int>(x);
            if (k > shapeKnots - 2) k = shapeKnots - 2;
            const double f = x - k;
            v += shape[k] * (1. - f) + shape[k + 1] * f;
        }
        if (v < vLow) v = vLow;
        if (v > vHigh) v = vHigh;
        f0_dac[i] = getNormalizedValue(v);
    }

    return f0_dac;
}

} // namespace reSIDfp
