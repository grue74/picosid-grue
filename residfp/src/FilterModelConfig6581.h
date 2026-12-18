/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2026 Leandro Nini <drfiemost@users.sourceforge.net>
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

#ifndef FILTERMODELCONFIG6581_H
#define FILTERMODELCONFIG6581_H

#include "FilterModelConfig.h"

#include <vector>

#include <memory>

#include "Dac.h"

#include "siddefs-fp.h"

namespace reSIDfp
{

class Integrator6581;

/**
 * Calculate parameters for 6581 filter emulation.
 */
class FilterModelConfig6581 final : public FilterModelConfig
{
    friend struct PicosidExport;    // picosid: the fixed-point filter's exporter
private:
    static std::unique_ptr<FilterModelConfig6581> instance;
    // This allows access to the private constructor
    friend std::unique_ptr<FilterModelConfig6581>::deleter_type;

public:
    /*
     * The ratio of the resistors of the mixer input for filter signals
     * compared to the voice ones.
     * See the 6581 filter schematic.
     */
    static constexpr double VF_TR_RATIO = 1.07;

private:
    static constexpr unsigned int DAC_BITS = 11;

    /**
     * Power bricks generate voltages slightly out of spec
     */
    static constexpr double VOLTAGE_SKEW = 1.015;

    /// Transistor parameters.
    //@{
    const double WL_vcr;        ///< W/L for VCR
    const double WL_snake;      ///< W/L for "snake"
    //@}

    /// DAC parameters.
    //@{
    const double dac_zero;
    /// volts over the whole FC range (2.63 nominal, times the DAC slope)
    double dac_scale;
    //@}

    /// DAC lookup table
    Dac dac;

    /// 2R/R ratio of the cutoff DAC
    double dacRatio;

    /// Resonance strength (ladder gain divisor, 1.0 = nominal)
    double resonanceStrength;

    /// Op-amp gain around the working point (1.0 = measured curve)
    double opampGain;

    /// Op-amp transfer curve in use (measured curve reshaped by opampGain)
    std::vector<Spline::Point> opampPoints;

    /// Output stage: volume gain divisor (n = vol / volumeDiv), the output
    /// source follower's k*Rext (uCox * W/L * Rext, 1/V; 0 = no follower)
    /// and its body effect gamma (V^0.5).
    double volumeDiv;
    double followerKR;
    double followerGamma;

    /// Volume table (op-amp, divisor) plus the follower, if any.
    void buildVolume();

    /// Op-amp output loading: per normalized output voltage, 1/(Vddt - vo)
    /// (1/V) and the open-loop gain magnitude |dvo/dvx| of the op-amp curve
    /// in use; loadK converts an integrator current (raw units) times
    /// 1/(Vddt - vo) into a normalized voltage (load transistor W/L 2.16).
    /// One table, the two values side by side (index 2 i, 2 i + 1): one
    /// cache line per lookup in the per-cycle code (2026-12-13).
    std::vector<float> loadTable;
    double loadK;
    void buildLoadTables();

    void buildResonance();

    /// Voltage Controlled Resistors
    //@{
#ifdef RESIDFP_SAMPLED
    uint16_t vcr_nVg[1];        // not built (the fixed filter has its own)
#else
    uint16_t vcr_nVg[1 << 16];
#endif
    double vcr_n_Ids_term[sampledLen(1 << 16)];
    //@}

    double vcr_mult;
    CapsType m_capsType;

    // Voice DC offset LUT
    double voiceDC[256];
    /// envelope DAC output per envelope value (for the voice DC)
    double voiceEnvOut[256];
    /// offset added to the voices' 5 V base DC, volts (setVoiceDC)
    double voiceDCOffset = 0.;
    /// unfiltered voices' DC at the mixer: voiceDC, or without the offset
    /// (EXPERIMENT: env RESIDFP_EXP_DC_FILTER_ONLY=1)
    double voiceDCMixer[256];
    bool dcFilterOnly = false;

    void buildVoiceDC();

    /// summer op-amp working point shift, volts (setSummerShift)
    double summerShiftVolts = 0.;

private:
    double getDacZero(double adjustment) const { return dac_zero + 2. * adjustment - 1.; }

    void updateParams();

public:
    /// The shared config is getInstance(); a SID with its own chip profile
    /// makes its own (SID(true)), so its settings don't reach other chips.
    FilterModelConfig6581();
    ~FilterModelConfig6581() = default;

    /**
     * picosid (a board builds a profile in ~2.7 s): while set, the constructor
     * and the setters leave the op-amp tables (opamp_rev, summer, mixer,
     * volume, resonance, load) alone; buildTables() then builds them once from
     * the final settings. The result is the same as building them as the
     * setters go (each table is a function of the settings at its build).
     */
    static bool deferTables;
    void buildTables();

protected:
    /**
     * On 6581 the DC offset varies between ~5.0V and ~5.214V depending on
     * the envelope value.
     */
    inline double getVoiceDC(uint8_t env) const override
    {
        return voiceDC[env];
    }

    inline double getMixerVoiceDC(uint8_t env) const override
    {
        return voiceDCMixer[env];
    }

public:
    static FilterModelConfig6581* getInstance();

    void setFilterRange(double adjustment);

    void setCaps(CapsType type);

    /**
     * Construct an 11 bit cutoff frequency DAC output voltage table.
     * Ownership is transferred to the requester which becomes responsible
     * of freeing the object when done.
     *
     * @param adjustment
     * @return the DAC table
     */
    uint16_t* getDAC(double adjustment, const double* shape = nullptr, int shapeKnots = 0) const;

    /**
     * Set the 2R/R ratio of the cutoff DAC (2.20 by default; 2.00 is an ideal,
     * linear DAC). Larger values deepen the drops at the bit carries
     * (FC 255/256, 511/512, 1023/1024). Filters pick it up at their next
     * setFilterCurve().
     */
    void setDacRatio(double ratio);

    /// Cutoff DAC slope: scale of dac_scale (1.0 = nominal 2.63 V)
    void setDacSlope(double slope);

    double getDacRatio() const { return dacRatio; }

    /**
     * Resonance strength: the resonance ladder gain (1/Q) is divided by it,
     * so 2.0 doubles Q, 0.5 halves it (1.0 = nominal). At resonance 15 the
     * 6581 ladder gain is zero, so there the op-amp gain is what counts.
     * Rebuilds the resonance table (shared by all 6581 filters).
     */
    void setResonanceStrength(double strength);

    /**
     * Op-amp gain: the measured op-amp transfer curve is made steeper (> 1)
     * or flatter (< 1) around its working point. The 6581 op-amps have low
     * gain, which makes the integrators lossy and limits the resonance (Q
     * about 1.75 at resonance 15), and shapes the filter distortion.
     * Rebuilds all op-amp tables (shared by all 6581 filters): slow, call
     * only when the value really changes.
     */
    void setOpampGain(double gain);

    /**
     * Output stage, traced from the 6581R4 die (2026-12-02):
     * volumeDiv: the volume op-amp gain is vol / volumeDiv (reSIDfp 12; the
     * die's W/L give ~9.8). kR: the NMOS source follower from VDD to AUDIO
     * OUT (W/L 65) with the board's 1 kOhm as its load, as uCox*W/L*Rext
     * (0 = none, the classic model; ~1.3 with uCox 20e-6). gamma: its body
     * effect (V^0.5, 0 = none). The follower's output is shifted back so
     * the op-amp working point keeps its voltage (its gain < 1 makes the
     * output quieter). Rebuilds the volume tables: call only on a change.
     */
    void setOutputStage(double volumeDiv, double kR, double gamma);

    /// [2 i] = 1/(Vddt - vo), [2 i + 1] = open-loop gain magnitude
    const float* getLoadTable() const { return loadTable.data(); }
    const double* getLoadK() const { return &loadK; }

    /**
     * Voice range: the swing of the voice signals at the filter summer and
     * the mixer, as a multiple of the nominal 1.5 V (reSIDfp's own note: the
     * chip should be ~3.571 V). More swing drives the summer op-amp harder,
     * so filtered voices distort and saturate sooner, most with several
     * voices in the filter. Per sample, no tables: cheap, live.
     */
    void setVoiceRange(double scale);

    /**
     * Voice DC: volts added to the voices' base DC level (reSIDfp: 5 V +
     * 0.2143 x envelope). Every voice routed into the filter brings its DC
     * into the summer, so this sets how much the filter's working point and
     * gain move with the number of filtered voices (a real 6581R4AR loses
     * ~5.5 dB with three voices in the filter, ~3 dB at low level; about
     * +1.0..1.1 V matches it). Also the mixer's DC. Live (256-entry table).
     */
    void setVoiceDC(double offset);

    /**
     * Summer op-amp working point: volts its op-amp curve is moved down
     * (0 = reSIDfp, the integrators' curve). Sets how much silent voices
     * routed into the filter pull its working point and gain. Live
     * (rebuilds the summer table).
     */
    void setSummerShift(double volts);

    inline double getWL_snake() const { return WL_snake; }

    /// picosid ablation: all the 6581's tables \a step times coarser
    void picosidDecimateTables6581(int step)
    {
        picosidDecimateTables(step);
        picosidDecimate(vcr_nVg, 1 << 16, step);
        picosidDecimate(vcr_n_Ids_term, 1 << 16, step);
    }

    inline uint16_t getVcr_nVg(int i) const { return vcr_nVg[i]; }
    inline uint16_t getVcr_n_Ids_term(int i) const
    {
        return to_uint16(vcr_n_Ids_term[i] * vcr_mult);
    }
    // only used if SLOPE_FACTOR is defined
    static inline constexpr double getUt() { return Ut; }
    inline double getN16() const { return N16; }
};

} // namespace reSIDfp

#endif
