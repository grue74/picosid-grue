/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2026 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004 Dag Lem <resid@nimrod.no>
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

#ifndef FILTER_H
#define FILTER_H

#include "FilterModelConfig.h"
#include "PicosidAblation.h"
#include "Integrator.h"
#include "Integrator6581.h"
#include "Integrator8580.h"
#include "Voice.h"

#include "siddefs-fp.h"

#include <cmath>

namespace reSIDfp
{

/**
 * SID filter base class
 */
class Filter
{
    friend class State;
    friend struct PicosidExport;    // picosid: the fixed-point filter's exporter

private:
    uint16_t* mixer;
    uint16_t* summer;
    uint16_t* resonance;
    uint16_t* volume;

    const FilterModelConfig& m_fmc;

    const Integrator& m_hpIntegrator;

    const Integrator& m_bpIntegrator;

    /// Current filter/voice mixer setting.
    uint16_t* currentMixer = nullptr;

    /// Filter input summer setting.
    uint16_t* currentSummer = nullptr;

    /// Filter resonance value.
    uint16_t* currentResonance = nullptr;

    /// Current volume amplifier setting.
    uint16_t* currentVolume = nullptr;

    /// Filter highpass state.
    int32_t Vhp = 0;

    /// Filter bandpass state.
    int32_t Vbp = 0;

    /// Filter lowpass state.
    int32_t Vlp = 0;

    /// Filter external input.
    float extin = 0;

    /// Filter cutoff frequency.
    uint16_t fc = 0;

    /// Routing to filter or outside filter
    //@{
    bool filt1 = false;
    bool filt2 = false;
    bool filt3 = false;
    bool filtE = false;
    //@}

    /// Switch voice 3 off.
    bool voice3off = false;

    /**
     * Summer spread strength (0 = off, the classic model; 1 = full).
     * The summer table treats all its input transistors as one, fed the
     * average input. Each transistor really conducts ~ (Vddt - v_k)^2, and
     * sum (b - v_k)^2 = n (b - avg)^2 + sum (v_k - avg)^2: the spread of
     * the inputs is missing, the more so the more voices are filtered.
     */
    double summerSpread = 0.;

    /**
     * Mixer spread strength (0 = off): the same correction for the audio
     * mixer, whose table also treats its "on" inputs (unrouted voices and
     * the selected filter outputs) as one transistor. Real chips mix
     * several filter modes quieter than the plain sum (fork test program
     * 18, 2026-12-08). nMixIn = the mixer's input count.
     */
    double mixerSpread = 0.;
    int nMixIn = 0;
    int nSumIn = 0;     // the summer's voice inputs (its table has 2 more)

    /// op-amp output loading (6581): strength (0 = off) and the tables
    float opampLoad = 0.f;
    const float* loadTable = nullptr;    ///< [2 i] 1/(Vddt - vo), [2 i + 1] open-loop gain
    // (NOT precomputing 1/(Vddt - vo)/(1 + gain): a last-bit float difference grows
    // through the feedback of the R4AR profiles, up to 591 output steps; 2026-12-13)
    const double* loadK = nullptr;

    /// move an op-amp output by the current flowing into it (raw integrator
    /// units, + = into the output) through its closed-loop output resistance
    inline int32_t loaded(int32_t v, int32_t iIn, float beta) const
    {
        const int idx = v < 0 ? 0 : (v > 65535 ? 65535 : v);
        const float k = opampLoad * static_cast<float>(*loadK);
        const float* const t = loadTable + 2 * idx;
        const float dv = k * static_cast<float>(iIn) * t[0]
            / (1.f + t[1] * beta);
        int32_t r = v + static_cast<int32_t>(dv);
        return r < 0 ? 0 : (r > 65535 ? 65535 : r);
    }

    /// Vddt in the normalized voltage scale (for the spread correction).
    double nVddt = 0.;

    /**
     * Oscillator leak (6581; leak test v2 of the fork's filter test, 2026-12-04/05).
     * A running oscillator leaks into the output whatever its envelope, its
     * routing, 3off or the filter mode: one path into the mixer sum (through
     * the volume), one added after the volume with the opposite sign; they
     * cancel near volume 3. Both carry the sum of the voices' waveform DAC
     * outputs, high-passed at ~5 Hz (a stopped oscillator leaks no DC: no
     * volume-register "digi" from the leak), each voice weighted by its
     * waveform. A voice routed into the filter leaks x (1 - routed * its own
     * envelope / 255) x a factor for the number of routed voices (leakCount:
     * 1, 0.5, 0.16 - leak tests v3/v4, 2026-12-05: a second routed voice
     * lowers the others' leak whether it plays, sits at envelope 0 or is
     * stopped). 0 = off.
     */
    double leakThru = 0., leakPast = 0.;
    float leakTri = 1.f, leakPulse = 1.f, leakNoise = 1.f, leakRouted = 0.f;
    float leakCount[4] = {1.f, 1.f, 0.5f, 0.16f};   // by the number of routed voices
    bool leakOn = false;
    double leakK = 0.;              // mixer units per waveform DAC unit (lazy)
    float leakLp[3] = {0.f, 0.f, 0.f};
    /// only voices routed into the filter leak (the 8580: chips 15 + 23, 2026-12-15)
    bool leakRoutedOnly = false;

    /// Highpass, bandpass, and lowpass filter modes.
    //@{
    bool hp = false;
    bool bp = false;
    bool lp = false;
    //@}

private:
    /// Current volume.
    uint8_t vol = 0;

    /// Filter enabled.
    bool enabled = true;

    /// Selects which inputs to route through filter.
    uint8_t filt = 0;

protected:
    /// which integrators the derived filter has (1 = Integrator6581,
    /// 2 = Integrator8580): clock() calls their solve() directly
    int integratorType = 0;

    /**
     * 8580 terms (measured on chips 15 + 23 with Golem, 2026-12-14/15; 0 = off, the 6581 has none):
     * routeDC: mixer DC step per voice routed into the filter (switching a voice into or out of
     * the filter thumps as softly as on the chips);
     * unroutedExcess: while a voice is routed, each unrouted voice at envelope >= 1 also reaches
     * the filter input at this fraction of its full-level waveform, times the number of routed
     * voices (low-voice onsets were 13 dB too loud at 400-800 Hz without it);
     * routedThru: a routed voice also reaches the mixer past the filter at this fraction (with
     * its envelope).
     */
    int32_t routeDC = 0;
    /**
     * volumeDC: output DC per volume step (8580 chip profiles, "sample level"): how loud
     * samples played through the volume register ($D418) are. 0 = none added (default).
     */
    int32_t volumeDC = 0;
    float unroutedExcess = 0.f;
    double unroutedK = 0.;          // filter input units per waveform DAC unit (lazy)
    float routedThru = 0.f;
    double routedThruK = 0.;        // mixer units per waveform DAC unit (lazy)

    /**
     * Update filter cutoff frequency.
     */
    virtual void updateCenterFrequency() = 0;

    /**
     * Update filter resonance.
     *
     * @param res the new resonance value
     */
    void updateResonance(uint8_t res) { currentResonance = resonance + (res * (1<<16)); }

    /// summer table for a number of filtered inputs, resonance table (for estimates)
    const uint16_t* getSummerTable(int inputs) const;
    const uint16_t* getResonanceTable(int res) const { return resonance + (res * (1<<16)); }

    /**
     * Mixing configuration modified (offsets change)
     */
    void updateMixing();

    /**
     * Get the filter cutoff register value
     */
    inline unsigned int getFC() const { return static_cast<unsigned int>(fc); }

    virtual void restartIntegrators() = 0;

    inline int32_t getNormalizedMixerVoiceDC(float v, uint8_t env) const
    {
        return m_fmc.getNormalizedMixerVoiceDC(v, env);
    }

    inline int32_t getNormalizedVoice(float v, uint8_t env) const
    {
        return m_fmc.getNormalizedVoice(v, env);
    }

    /// an unfiltered voice at the mixer: 6581 scaled by VF_TR_RATIO, with the
    /// mixer DC; 8580 like a filter input (no virtual call: 2026-12-13)
    inline int32_t getNormalizedMixerVoice(float v, uint8_t env) const
    {
        return m_fmc.getNormalizedMixerVoiceDC(v * m_fmc.getMixerVoiceScale(), env);
    }

    /// summer table index with the input spread taken into account
    int32_t spreadSummerIndex(const int32_t* in, int n, int32_t sum) const;
    int32_t spreadIndex(const int32_t* in, int n, int32_t sum, double strength) const;

    /// index into a summer or mixer table of n inputs (n << 16 entries, one
    /// for n = 0), clamped to it
    static int32_t tableIndex(int32_t index, int n)
    {
        const int32_t top = n == 0 ? 0 : (n << 16) - 1;
        return index < 0 ? 0 : (index > top ? top : index);
    }

public:
    /**
     * Summer spread strength, see summerSpread (0 = off).
     */
    /// op-amp output loading strength (1 = die estimate, 0 = off) and the
    /// 6581 config's tables
    /**
     * Oscillator leak: thru / past = the two paths' strengths (0 = off),
     * tri / pulse / noise = those waveforms' weight against the sawtooth,
     * routed = a routed voice's reduction per full envelope of its own.
     */
    void setLeak(double thru, double past, float tri, float pulse, float noise, float routed)
    {
        leakThru = thru;
        leakPast = past;
        leakTri = tri;
        leakPulse = pulse;
        leakNoise = noise;
        leakRouted = routed;
        leakOn = thru != 0. || past != 0.;
        leakK = 0.;     // the envelope DAC may have changed
    }

    void setLeakRoutedOnly(bool on) { leakRoutedOnly = on; }

    /// output DC per volume step (volumeDC)
    void setVolumeDC(int32_t dc) { volumeDC = dc; }

    void setOpampLoad(double strength, const float* table, const double* k)
    {
        loadTable = table;
        loadK = k;
        opampLoad = static_cast<float>(strength < 0. ? 0. : (strength > 8. ? 8. : strength));
    }

    void setSummerSpread(double strength)
    {
        summerSpread = strength < 0. ? 0. : (strength > 4. ? 4. : strength);
        nVddt = m_fmc.getNormalizedVddt();
    }

    void setMixerSpread(double strength)
    {
        mixerSpread = strength < 0. ? 0. : (strength > 4. ? 4. : strength);
        nVddt = m_fmc.getNormalizedVddt();
    }

    Filter(const FilterModelConfig& fmc,
           const Integrator& hpIntegrator,
           const Integrator& bpIntegrator);

    virtual ~Filter() = default;

    /**
     * Set the two external filter capacitors relative to their nominal
     * value (1.0 = nominal; 1.1 = 10 % larger).
     *
     * @param c1 CAP1A/B, on the integrator producing the lowpass output
     * @param c2 CAP2A/B, on the integrator producing the bandpass output
     */
    virtual void setCapacitors(double c1, double c2) = 0;

    /**
     * SID clocking - 1 cycle
     *
     * @param voice1 voice 1 in
     * @param voice2 voice 2 in
     * @param voice3 voice 3 in
     * @return filtered output, unsigned 16 bit
     */
    uint16_t clock(Voice& voice1, Voice& voice2, Voice& voice3);

    /// clock() for one integrator type: direct (inlinable) solve() calls
    template<class I>
    uint16_t clockWith(Voice& voice1, Voice& voice2, Voice& voice3);

    /**
     * Enable filter.
     *
     * @param enable
     */
    void enable(bool enable);

    /**
     * SID reset.
     */
    void reset();

    /**
     * Write Frequency Cutoff Low register.
     *
     * @param fc_lo Frequency Cutoff Low-Byte
     */
    void writeFC_LO(uint8_t fc_lo);

    /**
     * Write Frequency Cutoff High register.
     *
     * @param fc_hi Frequency Cutoff High-Byte
     */
    void writeFC_HI(uint8_t fc_hi);

    /**
     * Write Resonance/Filter register.
     *
     * @param res_filt Resonance/Filter
     */
    void writeRES_FILT(uint8_t res_filt);

    /**
     * Write filter Mode/Volume register.
     *
     * @param mode_vol Filter Mode/Volume
     */
    void writeMODE_VOL(uint8_t mode_vol);

    /**
     * Apply a signal to EXT-IN
     *
     * @param input a signed 16 bit sample
     */
    void input(int16_t input) { extin = input/65535.f; }

    void restart() { restartIntegrators(); Vhp = 0; Vlp = 0; Vbp = 0; }
};

} // namespace reSIDfp

#if RESIDFP_INLINING || defined(FILTER_CPP)

namespace reSIDfp
{

// the input spread corrections run every cycle: inline with clock (2026-12-13; were in Filter.cpp)
RESIDFP_INLINE
int32_t Filter::spreadSummerIndex(const int32_t* in, int n, int32_t sum) const
{
    return spreadIndex(in, n, sum, summerSpread);
}

RESIDFP_INLINE
int32_t Filter::spreadIndex(const int32_t* in, int n, int32_t sum, double strength) const
{
    // The table for n inputs is indexed by n * (average input). Find the
    // effective input vi' with n (b - vi')^2 = sum (b - v_k)^2, i.e.
    // (b - vi')^2 = (b - avg)^2 + spread / n, spread = sum (v_k - avg)^2.
    // 1/n from a table instead of two divisions (2026-12-13: shorter chain;
    // the result can differ in the last bit of a double, not in the index)
    if (ablation.floatSpread)
    {
        // picosid: the same in single precision (hardware on the Cortex-M33)
        static constexpr float RCPF[8] = { 0.f, 1.f, 1.f / 2, 1.f / 3, 1.f / 4, 1.f / 5, 1.f / 6, 1.f / 7 };
        const float rf = RCPF[n];
        const float avgf = static_cast<float>(sum) * rf;
        float spreadf = 0.f;
        for (int k = 0; k < n; k++)
        {
            const float d = static_cast<float>(in[k]) - avgf;
            spreadf += d * d;
        }
        const float bf = static_cast<float>(nVddt) - avgf;
        const float efff = static_cast<float>(nVddt)
            - std::sqrt(bf * bf + static_cast<float>(strength) * spreadf * rf);
        int32_t idxf = static_cast<int32_t>(efff * n + 0.5f);
        const int32_t topf = (n << 16) - 1;
        return idxf < 0 ? 0 : (idxf > topf ? topf : idxf);
    }
    static constexpr double RCP[8] = { 0., 1., 1. / 2, 1. / 3, 1. / 4, 1. / 5, 1. / 6, 1. / 7 };
    const double r = RCP[n];
    const double avg = static_cast<double>(sum) * r;
    double spread = 0.;
    for (int k = 0; k < n; k++)
    {
        const double d = in[k] - avg;
        spread += d * d;
    }
    const double b_avg = nVddt - avg;
    const double eff = nVddt - std::sqrt(b_avg * b_avg + strength * spread * r);
    int32_t idx = static_cast<int32_t>(eff * n + 0.5);
    const int32_t top = (n << 16) - 1;
    if (idx < 0) idx = 0;
    if (idx > top) idx = top;
    return idx;
}

RESIDFP_INLINE
uint16_t Filter::clock(Voice& voice1, Voice& voice2, Voice& voice3)
{
    return integratorType == 1 ? clockWith<Integrator6581>(voice1, voice2, voice3)
                               : clockWith<Integrator8580>(voice1, voice2, voice3);
}

template<class I>
RESIDFP_INLINE
uint16_t Filter::clockWith(Voice& voice1, Voice& voice2, Voice& voice3)
{
    const I& hpI = static_cast<const I&>(m_hpIntegrator);
    const I& bpI = static_cast<const I&>(m_bpIntegrator);

    // Waveform outputs
    const float wav1 = voice1.output();
    const float wav2 = voice2.output();
    const float wav3 = voice3.output();

    // Envelope outputs
    const uint8_t env1 = voice1.envelope()->output();
    const uint8_t env2 = voice2.envelope()->output();
    const uint8_t env3 = voice3.envelope()->output();

    // Voltage summer for filter input
    const int32_t vin1 = filt1 ? getNormalizedVoice(wav1, env1) : 0;
    const int32_t vin2 = filt2 ? getNormalizedVoice(wav2, env2) : 0;
    const int32_t vin3 = filt3 ? getNormalizedVoice(wav3, env3) : 0;
    const int32_t vinE = filtE ? getNormalizedVoice(extin, 0) : 0;
    const int32_t vres = currentResonance[Vbp];
    int32_t Vsum = vin1 + vin2 + vin3 + vinE + Vlp + vres;
    if (unlikely(unroutedExcess != 0.f))
    {
        const int nr = filt1 + filt2 + filt3;
        if (nr)
        {
            if (unroutedK == 0.)
                unroutedK = (getNormalizedVoice(1.f, 0) - getNormalizedVoice(-1.f, 0)) / 2.;
            float x = 0.f;
            if (!filt1 && env1) x += voice1.wavOut() * unroutedExcess * voice1.envFull();
            if (!filt2 && env2) x += voice2.wavOut() * unroutedExcess * voice2.envFull();
            if (!filt3 && env3) x += voice3.wavOut() * unroutedExcess * voice3.envFull();
            Vsum += static_cast<int32_t>(std::lround(nr * unroutedK * x));
        }
    }

    if (unlikely(summerSpread > 0.) && !ablation.noSummerSpread)
    {
        int32_t in[6];
        int n = 0;
        if (filt1) in[n++] = vin1;
        if (filt2) in[n++] = vin2;
        if (filt3) in[n++] = vin3;
        if (filtE) in[n++] = vinE;
        in[n++] = Vlp;
        in[n++] = vres;
        Vsum = spreadSummerIndex(in, n, Vsum);
    }

    // The table for n inputs has n << 16 entries. Upstream's plain sums stay
    // in it; the added terms (unrouted excess, ...) can leave it.
    Vsum = tableIndex(Vsum, nSumIn + 2);

    // Filter
    Vhp = currentSummer[Vsum];
    if (unlikely(opampLoad > 0.f) && !ablation.noOpampLoad)
    {
        // summer output sources the HP->BP integrator's current; feedback
        // fraction 1/(1 + inputs) (all summer "resistors" about equal)
        const int nin = 2 + filt1 + filt2 + filt3 + filtE;
        Vhp = loaded(Vhp, -hpI.getLastCurrent(), 1.f / (1 + nin));
        Vbp = hpI.solve(Vhp);
        // BP op-amp: sinks its own capacitor current, sources the next VCR's
        Vbp = loaded(Vbp, hpI.getLastCurrent() - bpI.getLastCurrent(), 1.f);
        Vlp = bpI.solve(Vbp);
        Vlp = loaded(Vlp, bpI.getLastCurrent(), 1.f);
    }
    else
    {
        Vbp = hpI.solve(Vhp);
        Vlp = bpI.solve(Vbp);
    }

    int32_t Vfilt = 0;
    if (lp) Vfilt += Vlp;
    if (bp) Vfilt += Vbp;
    if (hp) Vfilt += Vhp;

    // Voltage summer for mixer input
    // each voice's mixer level once (the mixer spread needs them again)
    const int32_t vmix1 = filt1 ? 0 : getNormalizedMixerVoice(wav1, env1);
    const int32_t vmix2 = filt2 ? 0 : getNormalizedMixerVoice(wav2, env2);
    // Voice 3 is silenced by voice3off if it is not routed through the filter
    const int32_t vmix3 = (filt3 || voice3off) ? 0 : getNormalizedMixerVoice(wav3, env3);
    const int32_t vmixE = filtE ? 0 : getNormalizedMixerVoice(extin, 0);
    int32_t Vmix = vmix1 + vmix2 + vmix3 + vmixE + Vfilt;
    if (unlikely(routedThru != 0.f))
    {
        if (routedThruK == 0.)
            routedThruK = (getNormalizedMixerVoice(1.f, 0) - getNormalizedMixerVoice(-1.f, 0)) / 2.;
        const float fx = (filt1 ? wav1 : 0.f) + (filt2 ? wav2 : 0.f) + (filt3 ? wav3 : 0.f);
        Vmix += static_cast<int32_t>(std::lround(routedThru * routedThruK * fx));
    }

    if (unlikely(mixerSpread > 0.) && nMixIn > 1 && !ablation.noMixerSpread)
    {
        int32_t in[7];
        int n = 0;
        if (!filt1) in[n++] = vmix1;
        if (!filt2) in[n++] = vmix2;
        if (!(filt3 || voice3off)) in[n++] = vmix3;
        if (!filtE) in[n++] = vmixE;
        if (lp) in[n++] = Vlp;
        if (bp) in[n++] = Vbp;
        if (hp) in[n++] = Vhp;
        Vmix = spreadIndex(in, n, Vmix, mixerSpread);
    }
    // after the spread: the best of three places against two 6581s' levels (2027-01-01);
    // the 8580 has no spread
    if (unlikely(routeDC != 0))
        Vmix += routeDC * (filt1 + filt2 + filt3);

    // As the summer's. With no mixer inputs at all (every input routed, no
    // filter mode) the table has one entry and the 8580's switch DC alone
    // takes Vmix below it (an access violation, 2026-12-16).
    Vmix = tableIndex(Vmix, nMixIn);

    if (unlikely(leakOn))
    {
        // mixer units per waveform DAC unit at full envelope: a leak of 1
        // is the voice itself at full level
        if (leakK == 0.)
            leakK = (getNormalizedMixerVoice(voice1.envFull(), 255)
                - getNormalizedMixerVoice(-voice1.envFull(), 255)) / 2.;
        Voice* const vv[3] = { &voice1, &voice2, &voice3 };
        const bool routed[3] = { filt1, filt2, filt3 };
        const float cn = leakCount[(filt1 ? 1 : 0) + (filt2 ? 1 : 0) + (filt3 ? 1 : 0)];
        float s = 0.f;
        for (int i = 0; i < 3; i++)
        {
            const float w = vv[i]->wavOut();
            leakLp[i] += (w - leakLp[i]) * 3.2e-5f;   // ~5 Hz at 1 MHz
            if (leakRoutedOnly && !routed[i])
                continue;
            const uint8_t wf = vv[i]->wave()->getWaveform();
            const float g = wf == 1 ? leakTri : (wf == 4 ? leakPulse : (wf == 8 ? leakNoise : 1.f));
            float rf = 1.f;
            if (routed[i])
            {
                rf = 1.f - leakRouted * static_cast<float>(vv[i]->envelope()->output()) / 255.f;
                rf = (rf < 0.f ? 0.f : rf) * cn;
            }
            s += rf * g * (w - leakLp[i]);
        }
        Vmix = tableIndex(Vmix + static_cast<int32_t>(std::lround(leakThru * leakK * s)),
                          nMixIn);
        const int32_t out = currentVolume[currentMixer[Vmix]] + volumeDC * vol
            + static_cast<int32_t>(std::lround(leakPast * leakK * s));
        return static_cast<uint16_t>(out < 0 ? 0 : (out > 65535 ? 65535 : out));
    }

    if (likely(volumeDC == 0))
        return currentVolume[currentMixer[Vmix]];
    const int32_t o = currentVolume[currentMixer[Vmix]] + volumeDC * vol;
    return static_cast<uint16_t>(o < 0 ? 0 : (o > 65535 ? 65535 : o));
}

} // namespace reSIDfp

#endif

#endif
