/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2020 Leandro Nini <drfiemost@users.sourceforge.net>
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

#ifndef FILTERMODELCONFIG8580_H
#define FILTERMODELCONFIG8580_H

#include "FilterModelConfig.h"

#include <memory>

#include "siddefs-fp.h"

namespace reSIDfp
{

class Integrator8580;

/**
 * Calculate parameters for 8580 filter emulation.
 */
class FilterModelConfig8580 final : public FilterModelConfig
{
private:
    static std::unique_ptr<FilterModelConfig8580> instance;
    // This allows access to the private constructor
    friend std::unique_ptr<FilterModelConfig8580>::deleter_type;
    friend struct PicosidExport;    // picosid: a config per profile build (RESIDFP_SAMPLED)

private:
    /**
     * Reference voltage generated from Vcc by a voltage divider
     */
    static constexpr double Vref = 4.75;

    /**
     * Power bricks generate voltages slightly out of spec
     */
    static constexpr double VOLTAGE_SKEW = 1.01;

private:
    /// chipRes: setChipResonance's, built in at once (picosid: no second resonance build)
    explicit FilterModelConfig8580(double chipRes = 1.0);
    ~FilterModelConfig8580() = default;

    /// Resonance strength (ladder gain divisor, 1.0 = nominal)
    double resonanceStrength = 1.0;

    /// Chip resonance (setChipResonance), on top of resonanceStrength
    double chipResonance = 1.0;

    /// Build the resonance table from resonanceStrength x chipResonance
    void rebuildResonance();

protected:
    inline double getVoiceDC(uint8_t) const override { return getVref(); }

    /// getVoiceDC for every envelope value (voiceDCTable, mixerVoiceDCTable)
    double vrefTable[256];

public:
    /**
     * Resonance strength: the resonance ladder gain (1/Q) is divided by it,
     * so 2.0 doubles Q, 0.5 halves it (1.0 = nominal). Rebuilds the resonance
     * table (shared by all 8580 filters).
     */
    void setResonanceStrength(double strength);

    /**
     * A chip's own resonance (8580 chip profiles), multiplied with the
     * resonance strength: 1.0 = the measured chips' average (default).
     */
    void setChipResonance(double strength);

    static FilterModelConfig8580* getInstance();

    static inline constexpr double getVref() { return Vref * VOLTAGE_SKEW; }
};

} // namespace reSIDfp

#endif
