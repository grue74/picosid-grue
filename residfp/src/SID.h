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

#ifndef SIDFP_H
#define SIDFP_H

#include <memory>

#include <cassert>
#include <cstdint>

#include "residfp/residfp_defs.h"
#include "siddefs-fp.h"
#include "ExternalFilter.h"
#include "Filter.h"
#include "Voice.h"
#include "Limiter.h"
#include "Noise.h"

#include "State.h"

namespace reSIDfp
{

class Filter;
class Filter6581;
class FilterModelConfig6581;
class Filter8580;
class Resampler;

/**
 * SID error exception.
 */
class SIDError
{
private:
    const char* message;

public:
    explicit SIDError(const char* msg) :
        message(msg) {}
    const char* getMessage() const { return message; }
};

/**
 * MOS6581/MOS8580 emulation.
 */
class SID
{
    friend class State;
    friend struct PicosidExport;    // picosid: the fixed-point filter's exporter

private:
    /// Currently active filter
    Filter* filter;

    /// true: this chip has its own 6581 filter model config (deleted with it)
    const bool ownConfig6581;

    /// The 6581 filter model config: the shared one, or this chip's own
    FilterModelConfig6581* const config6581;

    /// Filter used, if model is set to 6581
    Filter6581* const filter6581;

    /// Filter used, if model is set to 8580
    Filter8580* const filter8580;

    /// Resampler used by audio generation code.
    std::unique_ptr<Resampler> resampler;

    /**
     * External filter that provides high-pass and low-pass filtering
     * to adjust sound tone slightly.
     */
    ExternalFilter externalFilter;

    /// SID voices
    Voice voice[3];

    Noise m_noise;

    /// Used to amplify the output by x/2 to get an adequate playback volume
    int scaleFactor;

    /// Time to live for the last written value
    int busValueTtl;

    /// Current chip model's bus value TTL
    int modelTTL;

    /// Time until #voiceSync must be run.
    unsigned int nextVoiceSync;

    /// picosid ablation: the filter divider's phase, and the held filter output
    int filterPhase = 0;
    int32_t lastFiltInput = 0;

    unsigned int offset_6581;

    /// Currently active chip model.
    ChipModel model;

    /// Currently selected combined waveforms strength.
    CombinedWaveforms cws;

    // Dac leakage
    double dacLeakage;

    /// 6581 waveform DAC saturation cubic on (reSIDfp default)
    bool dacSaturation;

    /// 6581 oscillator leak level (1 = the leak test fit, 0 = off) and the
    /// scale of the envelope DAC's level 0 (1 = classic)
    double leak6581;
    double envLeak6581;

    /// Last written value
    uint8_t busValue;

    /// Paddle coordinates.
    //@{
    uint8_t paddleX = 0xff;
    uint8_t paddleY = 0xff;
    //@}

    /**
     * Emulated nonlinearity of the envelope DAC.
     *
     * @See Dac
     */
    float envDAC[256];

    /**
     * Emulated nonlinearity of the oscillator DAC.
     *
     * @See Dac
     */
    float oscDAC[4096];

    /// Parameters for save state
    Params* p;

private:
    /**
     * Age the bus value and zero it if it's TTL has expired.
     *
     * @param n the number of cycles
     */
    void ageBusValue(int n);

    /**
     * Calculate the numebr of cycles according to current parameters
     * that it takes to reach sync.
     *
     * @param sync whether to do the actual voice synchronization
     */
    void voiceSync(bool sync);

    /// clock waveform generators
    inline void clockWaveGen()
    {
        voice[0].wave()->clock();
        voice[1].wave()->clock();
        voice[2].wave()->clock();
    }

    /// clock envelope generators
    inline void clockEnvGen()
    {
        voice[0].envelope()->clock();
        voice[1].envelope()->clock();
        voice[2].envelope()->clock();
    }

    /// clock internal and external filters
    inline int32_t clockFilt()
    {
        // picosid ablation: the filter every Nth cycle (point-sampled voices, the output
        // held in between); the voices' output() still runs every cycle (side effects)
        if (unlikely(ablation.filterDivider > 1))
        {
            if (++filterPhase < ablation.filterDivider)
            {
                voice[0].output();
                voice[1].output();
                voice[2].output();
                return externalFilter.clock(lastFiltInput);
            }
            filterPhase = 0;
        }
#if defined(__x86_64__) || defined(__i386__)
        if (unlikely(ablation.timeFilter))
        {
            const unsigned long long t0 = __builtin_ia32_rdtsc();
            const uint16_t f = filter->clock(voice[0], voice[1], voice[2]);
            ablation.filterTicks += __builtin_ia32_rdtsc() - t0;
            ablation.filterCalls++;
            lastFiltInput = static_cast<int32_t>(f) + INT16_MIN;
            return externalFilter.clock(lastFiltInput);
        }
#endif
        uint16_t filtOutput = unlikely(ablation.fixedClock != nullptr)
            ? ablation.fixedClock(voice) : filter->clock(voice[0], voice[1], voice[2]);
        int32_t exFiltInput = static_cast<int32_t>(filtOutput) + INT16_MIN;
        lastFiltInput = exFiltInput;
        return externalFilter.clock(exFiltInput);
    }

    /// scale and limit output
    inline int16_t getOutput()
    {
        const int32_t out = (scaleFactor * resampler->output()) / 2;
        return Limiter::softClip(out + m_noise.output());
    }

private:
    SID(const SID&) = delete;
    SID& operator=(const SID&) = delete;

public:
    /**
     * @param ownFilterConfig6581 false: the 6581 filter model settings
     *     (DAC ratio/slope, op-amp gain, resonance strength, output stage,
     *     voice range/DC, summer shift, filter range, caps) are shared with
     *     every other SID made with false. true: this chip gets its own
     *     (a separate chip profile); building it takes a moment.
     */
    explicit SID(bool ownFilterConfig6581 = false);
    ~SID();

    /// true if this chip has its own 6581 filter model config
    bool hasOwnFilterConfig6581() const { return ownConfig6581; }

    /**
     * Set chip model.
     *
     * @param model chip model to use
     * @throw SIDError
     */
    void setChipModel(ChipModel model);

    /**
     * Get currently emulated chip model.
     */
    ChipModel getChipModel() const { return model; }

    /// picosid: the 8580's voice DACs as setChipModel(CSG8580) makes them (default DAC
    /// leakage), without a SID (a RESIDFP_SAMPLED profile build has no 8580 filter)
    static void voiceDACs8580(float osc[4096], float env[256]);

    /**
     * Set combined waveforms strength.
     *
     * @param cws strength of combined waveforms
     * @throw SIDError
     */
    void setCombinedWaveforms(CombinedWaveforms cws);

    /**
     * SID reset.
     */
    void reset();

    /**
     * 16-bit input (EXT IN). Write 16-bit sample to audio input. NB! The caller
     * is responsible for keeping the value within 16 bits. Note that to mix in
     * an external audio signal, the signal should be resampled to 1MHz first to
     * avoid sampling noise.
     *
     * @param value input level to set
     */
    void input(int value);

    /**
     * Read registers without altering state.
     *
     * @param offset SID register to read
     * @return value read from chip
     */
    uint8_t peek(int offset) const;

    /**
     * Read registers.
     *
     * Reading a write only register returns the last char written to any SID register.
     * The individual bits in this value start to fade down towards zero after a few cycles.
     * All bits reach zero within approximately $2000 - $4000 cycles.
     * It has been claimed that this fading happens in an orderly fashion,
     * however sampling of write only registers reveals that this is not the case.
     * NOTE: This is not correctly modeled.
     * The actual use of write only registers has largely been made
     * in the belief that all SID registers are readable.
     * To support this belief the read would have to be done immediately
     * after a write to the same register (remember that an intermediate write
     * to another register would yield that value instead).
     * With this in mind we return the last value written to any SID register
     * for $2000 cycles without modeling the bit fading.
     *
     * @param offset SID register to read
     * @return value read from chip
     */
    uint8_t read(int offset);

    /**
     * Write registers.
     *
     * @param offset chip register to write
     * @param value value to write
     */
    void write(int offset, uint8_t value);

    /**
     * Setting of SID sampling parameters.
     *
     * Use a clock freqency of 985248Hz for PAL C64, 1022730Hz for NTSC C64.
     * The default end of passband frequency is pass_freq = 0.9*sample_freq/2
     * for sample frequencies up to ~ 44.1kHz, and 20kHz for higher sample frequencies.
     *
     * For resampling, the ratio between the clock frequency and the sample frequency
     * is limited as follows: 125*clock_freq/sample_freq < 16384
     * E.g. provided a clock frequency of ~ 1MHz, the sample frequency can not be set
     * lower than ~ 8kHz. A lower sample frequency would make the resampling code
     * overfill its 16k sample ring buffer.
     *
     * The end of passband frequency is also limited: pass_freq <= 0.9*sample_freq/2
     *
     * E.g. for a 44.1kHz sampling rate the end of passband frequency
     * is limited to slightly below 20kHz.
     * This constraint ensures that the FIR table is not overfilled.
     *
     * @param clockFrequency System clock frequency at Hz
     * @param method sampling method to use
     * @param samplingFrequency Desired output sampling rate
     * @throw SIDError
     */
    void setSamplingParameters(
        double clockFrequency,
        SamplingMethod method,
        double samplingFrequency
    );

    /**
     * Clock SID forward using chosen output resampling algorithm.
     *
     * @param cycles c64 clocks to clock
     * @param buf audio output buffer
     * @return number of samples produced
     */
    int clock(unsigned int cycles, int16_t* buf);

    /**
     * Clock SID forward using chosen output resampling algorithm.
     *
     * @param buf audio output buffer
     * @param bufSize the buffer size
     * @return number of c64 clocks run
     */
    int clock(int16_t* buf, int bufSize);

    /**
     * Clock SID forward with no audio production.
     * Only the digital parts are emulated,
     * the analog stage is ignored.
     *
     * @param cycles c64 clocks to clock.
     */
    void clockDigital(unsigned int cycles);

    /**
     * Clock SID forward with no audio production.
     *
     * @note:
     * You can't mix this method of clocking with the audio-producing
     * clock() because components that don't affect OSC3/ENV3 are not
     * emulated.
     *
     * @param cycles c64 clocks to clock.
     */
    void clockSilent(unsigned int cycles);

    /**
     * Set filter curve parameter for 6581 model.
     *
     * @see Filter6581::setFilterCurve(double)
     */
    void setFilter6581Curve(double filterCurve);

    /**
    * Set filter range parameter for 6581 model
    *
    * @see Filter6581::setFilterRange(double)
    */
    void setFilter6581Range(double adjustment);

    /**
     * Set filter curve parameter for 8580 model.
     *
     * @see Filter8580::setFilterCurve(double)
     */
    void setFilter8580Curve(double filterCurve);

    /**
     * 8580 chip settings (chip profiles; the defaults are the measured chips' average):
     * resonance (1.0 = default, shared by all 8580s like the cutoff curve),
     * filter-switch DC: the mixer DC step per voice routed into the filter (-205 = default,
     * chips 15 and 23; 0 = reSIDfp's own step, the louder click of chip 16),
     * sample level: output DC per volume step, how loud samples played through the volume
     * register are (0 = default, about -12 dB re a voice; +40 = chips 15 and 23, -25 dB;
     * negative = louder, a sample-playing 8580).
     */
    void setFilter8580Resonance(double strength);
    void setFilter8580SwitchDC(int dc);
    void setFilter8580SampleLevel(int dc);

    /**
     * Enable filter emulation.
     *
     * @param enable false to turn off filter emulation
     */
    void enableFilter(bool enable);

    /**
     * Set paddle coordinates.
     */
    void setPaddle(uint8_t x, uint8_t y);

    /*
     * Set the DAC leakage level.
     */
    void setDacLeakage(double level);

    /*
     * Set the 6581 wave offset.
     */
    void setOffset6581(double offset);

    /*
     * Set the DC-Blocker resistance.
     */
    void setDCBRes(double res);

    /**
     * Set caps for 6581 model.
     */
    void set6581caps(CapsType type);

    /**
     * Set the two external filter capacitors of this chip relative to their
     * nominal value (1.0 = nominal), for both models. Real boards use 10 %
     * parts, so C1 and C2 are rarely a matched pair: their product moves the
     * cutoff, their ratio the resonance. Cheap; can be changed while playing.
     *
     * @param c1 CAP1A/B (lowpass integrator)
     * @param c2 CAP2A/B (bandpass integrator)
     */
    void setFilterCapacitors(double c1, double c2);

    /**
     * Set the 2R/R ratio of the 6581 cutoff DAC (default 2.20, 2.00 = ideal)
     * and rebuild this chip's cutoff table. The DAC model is shared by all
     * 6581 filters; call this for each chip.
     */
    void setFilter6581DacRatio(double ratio);

    /**
     * Set the slope of the 6581 cutoff DAC voltage (1.0 = nominal 2.63 V
     * over the FC range; more = steeper cutoff curve, FC 0 stays) and
     * rebuild this chip's cutoff table. Shared model, call for each chip.
     */
    void setFilter6581DacSlope(double slope);

    /**
     * 6581 threshold voltage offset in volts (0 = classic model): one
     * process value for the snake and the VCRs of both integrators.
     * Per chip, live.
     */
    void setFilter6581VthOffset(double volts);

    /// picosid ablation: the 6581 filter's tables \a step times coarser (call after the
    /// chip profile is applied: profile settings may rebuild tables)
    void picosidDecimateTables(int step);

    /**
     * Scale the 6581 snake resistor W/L (1.0 = nominal 1/115; larger = lower
     * resistance = higher floor of the cutoff curve). Per chip, cheap, can be
     * changed while playing.
     */
    void setFilter6581SnakeScale(double scale);

    /**
     * Scale the 6581 filter Q (1.0 = nominal) at every resonance value
     * without moving the cutoff. Per chip, cheap, can be changed while
     * playing.
     */
    void setFilter6581ResonanceQ(double q);

    /**
     * Set the 6581 waveform DAC "zero" level as a raw 12 bit DAC input
     * (0x380 = 896 by default). It sets the DC level of the voices going
     * into the filter and mixer, so it moves the filter working point
     * (distortion) and the volume register click level. Rebuilds the
     * waveform DAC table; does nothing when the value is unchanged.
     */
    void setOffset6581Value(unsigned int value);

    /**
     * 6581 waveform DAC saturation (the MDAC's cubic, on by default). It
     * adds a second harmonic of about -28 dB on a triangle at every level;
     * a real 6581R4AR (chip 13 of the fork's test recordings) doesn't have
     * it, and the chip 13 model turns it off. Rebuilds the waveform DAC
     * table; does nothing when unchanged. The environment variable
     * RESIDFP_EXP_NOSAT=1 (the fit tools') still forces it off.
     */
    void setWaveDacSaturation(bool enable);

    /**
     * User shape of the 6581 cutoff curve: DAC offsets in millivolts at
     * FC 0, 256, ..., 1792, 2047 (9 values). Per chip, live.
     */
    void setFilter6581CurveShape(const double* millivolts);

    /**
     * 6581 cutoff frequencies (Hz) at some FC values with this chip's
     * current filter settings (for showing the curve), see
     * Filter6581::estimateCutoffs. A few ms for 64 points.
     */
    void estimate6581Cutoffs(const unsigned int* fcs, int count, double clockFrequency, double* hz) const;

    /**
     * Resonance strength for both models (1.0 = nominal, 2.0 = double Q).
     * Shared by all chips; rebuilds a table, call only on a change.
     */
    void setFilterResonanceStrength(double strength);

    /**
     * 6581 op-amp gain around the working point (1.0 = measured curve).
     * Higher means less integrator loss: more resonance, especially at
     * resonance 15, and a different distortion. Shared by all chips; rebuilds
     * all op-amp tables (slow), call only on a change.
     */
    void setFilter6581OpampGain(double gain);

    /**
     * 6581 output stage: volume divisor (12 = classic), output follower
     * k*Rext (0 = none, classic) and its body effect gamma. Shared by all
     * chips; rebuilds the volume tables, call only on a change.
     */
    void setFilter6581OutputStage(double volumeDiv, double kR, double gamma);

    /**
     * 6581 op-amp output loading (1 = die estimate, 0 = off, classic): the
     * VCR/snake currents pull the op-amp outputs through their weak load
     * transistors. Per chip, live.
     */
    void setFilter6581OpampLoad(double strength);

    /**
     * 6581 oscillator leak: a running oscillator still reaches the output,
     * past its envelope, its routing, 3off and the filter mode (two paths,
     * through the volume and after it, opposite signs). 1 = the fork's leak
     * test fit (about -43 dB at volume 15), 0 = off (classic). Per chip, live.
     */
    void setLeak6581(double level);

    /**
     * 6581 envelope DAC at level 0 (the routed envelope-0 leak) as a multiple
     * of reSIDfp's (1 = classic; the leak test: 0.3-0.5, one chip 1.65). Per
     * chip; rebuilds the DAC tables, call only on a change.
     */
    void setEnvLeak6581(double scale);

    /**
     * 6581 voice range: voice signal swing at the filter summer / mixer as a
     * multiple of the nominal 1.5 V (1.0 = reSIDfp default). Shared by all
     * chips, per sample (live).
     */
    void setFilter6581VoiceRange(double scale);

    /**
     * 6581 voice DC: volts added to the voices' 5 V base DC (0 = reSIDfp
     * default). Shared by all chips, live.
     */
    void setFilter6581VoiceDC(double offset);

    /**
     * 6581 filter summer op-amp working point, volts down (0 = reSIDfp
     * default). Shared by all chips, live.
     */
    void setFilter6581SummerShift(double volts);

    /**
     * 6581: mixer DC step per voice routed into the filter (mixer units): the level of
     * $D418 samples while voices go through the filter (Mahoney's 8-bit samples).
     */
    void setFilter6581SwitchDC(int dc);

    /**
     * 6581 filter summer input spread (0 = classic model, 1 = every input
     * transistor conducting on its own): more distortion the more the
     * summer inputs differ, i.e. with several filtered voices. Per chip, live.
     */
    void setFilter6581SummerSpread(double strength);

    /**
     * 6581 audio mixer input spread (0 = classic model): the summer spread's
     * correction for the mixer; mixed filter modes and several unrouted
     * voices come out quieter. Per chip, live.
     */
    void setFilter6581MixerSpread(double strength);

    /**
     * Set strong P+S for 6581 model.
     */
    void enableStrongPS(bool enable);

    /*
     * Set the background noise level.
     */
    void setNoiseLevel(int level);
};

} // namespace reSIDfp

#if RESIDFP_INLINING || defined(SID_CPP)

#include <algorithm>

#include "resample/Resampler.h"

namespace reSIDfp
{

RESIDFP_INLINE
void SID::ageBusValue(int n)
{
    if (likely(busValueTtl != 0))
    {
        busValueTtl -= n;

        if (unlikely(busValueTtl <= 0))
        {
            busValue = 0;
            busValueTtl = 0;
        }
    }
}

RESIDFP_INLINE
int SID::clock(unsigned int cycles, int16_t* buf)
{
    assert(buf);

    ageBusValue(cycles);
    int s = 0;

    while (cycles != 0)
    {
        unsigned int delta_t = std::min(nextVoiceSync, cycles);

        if (likely(delta_t > 0))
        {
            for (unsigned int i = 0; i < delta_t; i++)
            {
                clockWaveGen();
                clockEnvGen();

                int32_t output = clockFilt();
                if (unlikely(resampler->input(output)))
                {
                    buf[s++] = getOutput();
                }
            }

            cycles -= delta_t;
            nextVoiceSync -= delta_t;
        }

        if (unlikely(nextVoiceSync == 0))
        {
            voiceSync(true);
        }
    }

    return s;
}

RESIDFP_INLINE
int SID::clock(int16_t* buf, int bufSize)
{
    assert(buf);
    assert(bufSize > 0);

    int cycles = 0;

    for (int s = 0; s < bufSize;)
    {
        unsigned int delta_t = nextVoiceSync;

        if (likely(delta_t > 0))
        {
            unsigned int i = 0;
            do
            {
                i++;
                clockWaveGen();
                clockEnvGen();

                int32_t output = clockFilt();
                if (unlikely(resampler->input(output)))
                {
                    buf[s++] = getOutput();
                    if (unlikely(s == bufSize))
                    {
                        break;
                    }
                }
            }
            while (i < delta_t);

            cycles += i;
            nextVoiceSync -= i;
        }

        if (likely(nextVoiceSync == 0))
        {
            voiceSync(true);
        }
    }

    ageBusValue(cycles);

    return cycles;
}

} // namespace reSIDfp

#endif

#endif
