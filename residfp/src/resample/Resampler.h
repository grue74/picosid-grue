/*
 * This file is part of libsidplayfp, a SID player engine.
 *
 * Copyright 2011-2024 Leandro Nini <drfiemost@users.sourceforge.net>
 * Copyright 2007-2010 Antti Lankila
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

#ifndef RESAMPLER_H
#define RESAMPLER_H

#include <cstdint>

namespace reSIDfp
{

/**
 * Abstraction of a resampling process. Given enough input, produces output.
 * Constructors take additional arguments that configure these objects.
 */
class Resampler
{
protected:
    Resampler() = default;

public:
    virtual ~Resampler() = default;

    /**
     * Input a sample into resampler. Output "true" when resampler is ready with new sample.
     *
     * @param sample input sample
     * @return true when a sample is ready
     */
    virtual bool input(int32_t sample) = 0;

    /**
     * Output a sample from resampler.
     *
     * @return resampled sample
     */
    virtual int32_t output() const = 0;

    virtual void reset() = 0;

protected:
    /**
     * The resamplers step their phase in 1/1024 cycle units. The integer
     * step truncates the exact clockFrequency / samplingFrequency ratio, which
     * made the output rate too high (PAL, 48 kHz, two-pass sinc: 48010 Hz,
     * +0.022 %): recorded audio drifted against the video.
     * This returns the part the integer step loses, in 1/2^32 units of
     * 1/1024 cycle; the resamplers carry it so the average step is exact.
     */
    static uint32_t stepFraction(double clockFrequency, double samplingFrequency)
    {
        const double step = clockFrequency / samplingFrequency * 1024.;
        const double frac = (step - static_cast<double>(static_cast<int>(step))) * 4294967296.;
        return frac >= 4294967295. ? 4294967295u : static_cast<uint32_t>(frac);
    }
};

} // namespace reSIDfp

#endif
