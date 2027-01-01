/*
 * This file is part of residfp-grue (libresidfp in the VICE fork vice-gsync).
 *
 * Copyright 2026 Jarkko Lehti <grue74@users.noreply.github.com>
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

#ifndef CHIPPROFILES_H
#define CHIPPROFILES_H

#include <cstddef>

#include "residfp/residfp_defs.h"

namespace reSIDfp
{

class SID;

/**
 * Chip profiles: settings fitted to recordings of real chips (vice-gsync's
 * SID settings use the same list). The rows are in chip_profiles_6581.inc and
 * chip_profiles_8580.inc, their values as "Resource=value;..." strings in VICE's
 * resource names and integer units; a value a profile doesn't name is stock
 * reSIDfp's.
 *
 * Use:
 *
 *     reSIDfp::SID sid(true);                  // own 6581 filter tables, see below
 *     sid.setChipModel(reSIDfp::MOS6581);
 *     reSIDfp::applyChipProfile(sid, "6581R4AR 3488 grue");
 *     sid.setSamplingParameters(...);
 *
 * Apply a profile after setChipModel() and before playing. It sets every value
 * the profiles set, so switching from one profile to another leaves nothing of
 * the first one; the calls and their order are vice-gsync's residfp_init() for a
 * chip with its own profile.
 *
 * - 6581: the filter tables are shared by every SID made with SID() (the
 *   default), so a profile applied to one of them changes them all. Make each
 *   chip with SID(true) to give chips different profiles.
 * - 8580: the cutoff curve and resonance are shared by every 8580 in the
 *   process, whatever the constructor: the last profile applied sets them for
 *   all. The filter-switch DC and the sample level are the chip's own.
 */
struct ChipProfile
{
    const char *name;           ///< "6581R4AR 3488 grue"
    const char *values;         ///< "SidResid6581FilterCurve=0;..."
    const char *description;    ///< a sentence about the chip, or nullptr
};

/// The 6581 settings of a profile, in VICE's units (see ChipProfiles.cpp)
struct ChipSettings6581
{
    int filterCurve, filterRange, combinedStrength, oldCaps;
    int capsC1, capsC2, dacRatio, dacSlope, vthOffset, opampLoad, leak, envLeak;
    int snake, resonanceQ, waveOffset, dacSaturation, voiceRange, voiceDc;
    int summerShift, summerSpread, mixerSpread, switchDc;
    int curveKnots[9];
    int resonanceStrength, opampGain, volumeDiv, outputStage, outputBody;
};

/// The 8580 settings of a profile, in VICE's units
struct ChipSettings8580
{
    int filterCurve, resonance, switchDc, sampleLevel;
};

/// Number of profiles of a chip model (stock reSIDfp is not one of them)
std::size_t chipProfileCount(ChipModel model);

/// Profile \a index (0 .. chipProfileCount() - 1) of a chip model
const ChipProfile &chipProfile(ChipModel model, std::size_t index);

/// A profile by its name (exact match), or nullptr
const ChipProfile *findChipProfile(ChipModel model, const char *name);

/// Stock reSIDfp's settings
ChipSettings6581 stockSettings6581();
ChipSettings8580 stockSettings8580();

/**
 * Settings from a "Resource=value;..." string, as VICE reads one: every value
 * it doesn't name is stock reSIDfp's, values are clamped to VICE's ranges,
 * unknown names are skipped. nullptr or "" gives stock reSIDfp.
 */
ChipSettings6581 parseChipSettings6581(const char *values);
ChipSettings8580 parseChipSettings8580(const char *values);

/// Apply settings to a chip (6581 or 8580 values, whatever the chip's model)
void applyChipSettings(SID &sid, const ChipSettings6581 &settings);
void applyChipSettings(SID &sid, const ChipSettings8580 &settings);

/**
 * Apply the profile \a name of the chip's model (sid.getChipModel()).
 * nullptr or "" applies stock reSIDfp. Returns false, changing nothing, when
 * the model has no profile of that name.
 */
bool applyChipProfile(SID &sid, const char *name);

} // namespace reSIDfp

#endif
