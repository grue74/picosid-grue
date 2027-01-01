/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2024 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004,2010 Dag Lem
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

#ifndef FILTERMODELCONFIG_H
#define FILTERMODELCONFIG_H

#include <algorithm>
#include <random>
#include <cassert>
#include <climits>

#include "OpAmp.h"
#include "Spline.h"
#include "Sampled.h"

#include "siddefs-fp.h"

namespace reSIDfp
{

class FilterModelConfig
{
    friend struct PicosidExport;    // picosid: the fixed-point filter's exporter
public:
#ifdef RESIDFP_SAMPLED
    /**
     * picosid: where the next config made keeps its summer, mixer, volume and resonance
     * tables (the fixed filter's parameter block: a sampled table has its layout), instead
     * of allocating its own. Taken by one config, then cleared.
     */
    struct Storage { uint16_t *summer, *mixer, *volume, *resonance; };
    static Storage nextTables;
#endif
    // The highpass summer has 2 - 6 inputs (bandpass, lowpass, and 0 - 4 voices).
    template<int i>
    struct summer_offset
    {
        static constexpr int value = summer_offset<i - 1>::value + sampledLen((2 + i - 1) << 16);
    };

    // The mixer has 0 - 7 inputs (0 - 4 voices and 0 - 3 filter outputs).
    template<int i>
    struct mixer_offset
    {
        static constexpr int value = mixer_offset<i - 1>::value + sampledLen((i - 1) << 16);
    };

protected:
    static inline uint16_t to_uint16(double x)
    {
        return static_cast<uint16_t>(x);
    }

protected:
    /// Capacitor value.
    const double C;

    /// Transistor parameters.
    //@{
    /// Thermal voltage: Ut = kT/q = 8.61734315e-5*T ~ 26mV
    static constexpr double k = 1.380649e-23;    // Boltzmann Constant
    static constexpr double q = 1.602176634e-19; // charge of an electron
    static constexpr double temp = 27;           // temperature in °C
    static constexpr double Ut = (k * (temp + 273.15)) / q;

    const double Vdd;           ///< Positive supply voltage
    const double Vth;           ///< Threshold voltage
    const double Vddt;          ///< Vdd - Vth
    double uCox;                ///< Transconductance coefficient: u*Cox
    //@}

    // Derived stuff
    const double vmin, vmax;
    const double denorm, norm;

    /// Fixed point scaling for 16 bit op-amp output.
    const double N16;

    /// Voice voltage swing: nominal (constructor) and current value.
    const double voice_voltage_range_nominal;
    double voice_voltage_range;

    /// Per-envelope voice DC, for the voice (filter input) and for an
    /// unfiltered voice at the mixer, and the mixer's voice scale. The chip
    /// configs set them (the same values as getVoiceDC / getMixerVoiceDC):
    /// the per-cycle code reads them without a virtual call (2026-12-13).
    const double* voiceDCTable = nullptr;
    const double* mixerVoiceDCTable = nullptr;
    float mixerVoiceScale = 1.f;

    /// Current factor coefficient for op-amp integrators.
    double currFactorCoeff;

    /// Lookup tables for gain and summer op-amps in output stage / filter.
    //@{
    uint16_t* mixer;          //-V730_NOINIT this is initialized in the derived class constructor
    uint16_t* summer;         //-V730_NOINIT this is initialized in the derived class constructor
    uint16_t* volume;         //-V730_NOINIT this is initialized in the derived class constructor
    uint16_t* resonance;      //-V730_NOINIT this is initialized in the derived class constructor
    //@}
    bool ownTables = true;    ///< allocated here (else RESIDFP_SAMPLED's nextTables)

    /// Reverse op-amp transfer function.
    uint16_t opamp_rev[sampledLen(1 << 16)]; //-V730_NOINIT this is initialized in the derived class constructor

private:
    FilterModelConfig(const FilterModelConfig&) = delete;
    FilterModelConfig& operator= (const FilterModelConfig&) = delete;

    inline double getVoiceVoltage(float value, uint8_t env) const
    {
        return value * voice_voltage_range + voiceDCTable[env];
    }

protected:
    /**
     * @param vvr voice voltage range
     * @param c   capacitor value
     * @param vdd Vdd supply voltage
     * @param vth threshold voltage
     * @param ucox u*Cox
     * @param opamp_voltage opamp voltage array
     * @param opamp_size opamp voltage array size
     */
    FilterModelConfig(
        double vvr,
        double c,
        double vdd,
        double vth,
        double ucox,
        const Spline::Point *opamp_voltage,
        int opamp_size
    );

    ~FilterModelConfig();

    void calcCurrFactorCoeff();

    /// (Re)build the reverse op-amp transfer table (opamp_rev) from a curve
    void buildOpampRev(const Spline::Point *opamp_voltage, int opamp_size);

    virtual double getVoiceDC(uint8_t env) const = 0;

    /// DC of an unfiltered voice at the mixer (default: the same)
    virtual double getMixerVoiceDC(uint8_t env) const { return getVoiceDC(env); }

    /**
     * The filter summer operates at n ~ 1, and has 5 fundamentally different
     * input configurations (2 - 6 input "resistors").
     *
     * Note that all "on" transistors are modeled as one. This is not
     * entirely accurate, since the input for each transistor is different,
     * and transistors are not linear components. However modeling all
     * transistors separately would be extremely costly.
     */
    inline void buildSummerTable(const OpAmp& opampModel)
    {
        const double r_N16 = 1. / N16;

        int idx = 0;
        for (int i = 0; i < 5; i++)
        {
            const int idiv = 2 + i;        // 2 - 6 input "resistors".
            const int size = idiv << 16;
            const double n = idiv;
            const double r_idiv = 1. / idiv;
            opampModel.reset();

            for (int k = 0; k < sampledLen(size); k++)
            {
                const int vi = sampledIndex(k, size);
                RESIDFP_PROGRESS();
                const double vin = vmin + vi * r_N16 * r_idiv; /* vmin .. vmax */
                summer[idx++] = getNormalizedValue(opampModel.solve(n, vin));
            }
        }
    }

    /**
     * The audio mixer operates at n ~ 8/6 (6581) or 8/5 (8580),
     * and has 8 fundamentally different input configurations
     * (0 - 7 input "resistors").
     *
     * All "on", transistors are modeled as one - see comments above for
     * the filter summer.
     */
    inline void buildMixerTable(const OpAmp& opampModel, double nRatio)
    {
        const double r_N16 = 1. / N16;

        int idx = 0;
        for (int i = 0; i < 8; i++)
        {
            const int idiv = (i == 0) ? 1 : i;
            const int size = (i == 0) ? 1 : i << 16;
            const double n = i * nRatio;
            const double r_idiv = 1. / idiv;
            opampModel.reset();

            for (int k = 0; k < sampledLen(size); k++)
            {
                const int vi = sampledIndex(k, size);
                RESIDFP_PROGRESS();
                const double vin = vmin + vi * r_N16 * r_idiv; /* vmin .. vmax */
                mixer[idx++] = getNormalizedValue(opampModel.solve(n, vin));
            }
        }
    }

    /**
     * 4 bit "resistor" ladders in the audio output gain
     * necessitate 16 gain tables.
     * From die photographs of the volume "resistor" ladders
     * it follows that gain ~ vol/12 (6581) or vol/16 (8580)
     * (assuming ideal op-amps and ideal "resistors").
     * steps: the 16 steps' strengths instead of 0..15 (the 6581's, measured).
     */
    inline void buildVolumeTable(const OpAmp& opampModel, double nDivisor, const double* steps = nullptr)
    {
        const double r_N16 = 1. / N16;

        int idx = 0;
        for (int n8 = 0; n8 < 16; n8++)
        {
            constexpr int size = 1 << 16;
            const double n = (steps != nullptr ? steps[n8] : n8) / nDivisor;
            opampModel.reset();

            for (int k = 0; k < sampledLen(size); k++)
            {
                const int vi = sampledIndex(k, size);
                RESIDFP_PROGRESS();
                const double vin = vmin + vi * r_N16; /* vmin .. vmax */
                volume[idx++] = getNormalizedValue(opampModel.solve(n, vin));
            }
        }
    }

    /**
     * 4 bit "resistor" ladders in the bandpass resonance gain
     * necessitate 16 gain tables.
     * From die photographs of the bandpass "resistor" ladders
     * it follows that 1/Q ~ ~res/8 (6581) or 2^((4 - res)/8) (8580)
     * (assuming ideal op-amps and ideal "resistors").
     */
    inline void buildResonanceTable(const OpAmp& opampModel, const double resonance_n[16])
    {
        const double r_N16 = 1. / N16;

        int idx = 0;
        for (int n8 = 0; n8 < 16; n8++)
        {
            constexpr int size = 1 << 16;
            opampModel.reset();

            for (int k = 0; k < sampledLen(size); k++)
            {
                const int vi = sampledIndex(k, size);
                RESIDFP_PROGRESS();
                const double vin = vmin + vi * r_N16; /* vmin .. vmax */
                resonance[idx++] = getNormalizedValue(opampModel.solve(resonance_n[n8], vin));
            }
        }
    }

public:
    /**
     * picosid ablation: resample a table in place from every \a step th entry with
     * linear interpolation, as if it were stored \a step times smaller. Segment by
     * segment (no interpolation across a segment's end).
     */
    template<typename T>
    static void picosidDecimate(T* t, int len, int step)
    {
        if (step <= 1 || len < 2)
            return;
        for (int i0 = 0; i0 < len - 1; i0 += step)
        {
            const int i1 = (i0 + step < len) ? i0 + step : len - 1;
            const double a = static_cast<double>(t[i0]);
            const double b = static_cast<double>(t[i1]);
            for (int i = i0 + 1; i < i1; i++)
            {
                const double v = a + (b - a) * (i - i0) / (i1 - i0);
                t[i] = static_cast<T>(v + (static_cast<T>(0.5) == 0 ? 0.5 : 0.));
            }
        }
    }

    /// picosid ablation: the op-amp, summer, mixer, volume and resonance tables \a step
    /// times coarser (see picosidDecimate)
    void picosidDecimateTables(int step)
    {
        picosidDecimate(opamp_rev, 1 << 16, step);
        // the layouts of summer_offset and mixer_offset (specialised after the class)
        for (int i = 0, off = 0; i < 5; off += (2 + i) << 16, i++)
            picosidDecimate(summer + off, (2 + i) << 16, step);
        for (int i = 1, off = 1; i < 8; off += i << 16, i++)
            picosidDecimate(mixer + off, i << 16, step);
        for (int i = 0; i < 16; i++)
        {
            picosidDecimate(volume + (i << 16), 1 << 16, step);
            picosidDecimate(resonance + (i << 16), 1 << 16, step);
        }
    }

    uint16_t* getVolume() const { return volume; }
    uint16_t* getResonance() const { return resonance; }
    uint16_t* getSummer() const { return summer; }
    uint16_t* getMixer() const { return mixer; }

    /// the mixer's voice scale (6581 VF_TR_RATIO, 8580 1)
    inline float getMixerVoiceScale() const { return mixerVoiceScale; }

    inline uint16_t getOpampRev(int i) const { return opamp_rev[i]; }
    inline double getVddt() const { return Vddt; }
    /// Vddt in the normalized 16 bit voltage scale (summer spread correction)
    inline double getNormalizedVddt() const { return N16 * (Vddt - vmin); }
    inline double getVth() const { return Vth; }

    // helper functions

    inline uint16_t getNormalizedValue(double value) const
    {
        return to_uint16(N16 * (value - vmin));
    }

    template<int N>
    inline uint16_t getNormalizedCurrentFactor(double wl) const
    {
        return to_uint16((1 << N) * currFactorCoeff * wl);
    }

    inline uint16_t getNVmin() const
    {
        return to_uint16(N16 * vmin);
    }

    /// a voice at the mixer (its own DC, getMixerVoiceDC)
    inline int32_t getNormalizedMixerVoiceDC(float value, uint8_t env) const
    {
        double v = value * voice_voltage_range + mixerVoiceDCTable[env];
        if (v < vmin) v = vmin;
        if (v > vmax) v = vmax;
        return static_cast<int32_t>(getNormalizedValue(v));
    }

    inline int32_t getNormalizedVoice(float value, uint8_t env) const
    {
        // clamped to the op-amp range: a larger voice swing (setVoiceRange)
        // must clip, not wrap around the lookup tables
        double v = getVoiceVoltage(value, env);
        if (v < vmin) v = vmin;
        if (v > vmax) v = vmax;
        return static_cast<int32_t>(getNormalizedValue(v));
    }
};

template<>
struct FilterModelConfig::summer_offset<0>
{
    static constexpr int value = 0;
};

template<>
struct FilterModelConfig::mixer_offset<1>
{
    static constexpr int value = 1;
};

template<>
struct FilterModelConfig::mixer_offset<0>
{
    static constexpr int value = 0;
};

} // namespace reSIDfp

#endif
