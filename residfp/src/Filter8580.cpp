/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2026 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
 * Copyright 2004,2010 Dag Lem <resid@nimrod.no>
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

#include "Filter8580.h"

#include "Integrator8580.h"

namespace reSIDfp
{

/**
 * W/L ratio of frequency DAC bit 0,
 * other bit are proportional.
 * When no bit are selected a resistance with half
 * W/L ratio is selected.
 */
constexpr double DAC_WL0 = 0.00615;

/**
 * Measured weight of each cutoff DAC bit relative to the ideal binary
 * ladder (fork, 2026-12-14). The real 8580's bits are not exact doubles:
 * the low bits are ~11 % weaker, the top bits ~4 %, so at the lowest
 * cutoffs (kick drums) the ideal ladder put the cutoff ~11 % too high and
 * the deep bass came out 1.5-3 dB too weak. Values = real chip / model
 * cutoff with only that bit set (saw probe f0 from the LP/BP harmonic ratio,
 * bits 9-10 from noise sweeps), mean of three 8580R5s (CSG 5092 x2, MOS 3488),
 * dry SID output. Cutoff superposition holds on the chips to ~1 %, so
 * per-bit weights describe every FC value. Bits 0-1 are not resolved by the
 * measurement (cutoff < 15 Hz) and take bit 2's value.
 */
constexpr double DAC_BIT_WEIGHT[11] =
{
    0.89, 0.89, 0.89, 0.895, 0.903, 0.926, 0.954, 0.961, 0.957, 0.966, 0.953
};

Filter8580::~Filter8580() = default;

double Filter8580::dacWL(unsigned int fc)
{
    double wl;
    double dacWL = DAC_WL0;
    if (fc)
    {
        wl = 0.;
        for (unsigned int i = 0; i < 11; i++)
        {
            if (fc & (1 << i))
            {
                wl += dacWL * DAC_BIT_WEIGHT[i];
            }
            dacWL *= 2.;
        }
    }
    else
    {
        wl = dacWL/2.;
    }
    return wl;
}

void Filter8580::updateCenterFrequency()
{
    const double wl = dacWL(getFC());
    hpIntegrator.setFc(wl);
    bpIntegrator.setFc(wl);
}

void Filter8580::setFilterCurve(double curvePosition)
{
    // Adjust cp
    // 1.2 <= cp <= 1.8
    cp = 1.8 - curvePosition * 3./5.;

    hpIntegrator.setV(cp);
    bpIntegrator.setV(cp);
}

} // namespace reSIDfp
