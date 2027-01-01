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

#include "ChipProfiles.h"

#include <cstdlib>
#include <cstring>

#include "SID.h"

namespace reSIDfp
{

namespace
{

// The rows (plain C, shared with vice-gsync's sidfilterpresets.c)
const ChipProfile profiles6581[] = {
#include "chip_profiles_6581.inc"
};

const ChipProfile profiles8580[] = {
#include "chip_profiles_8580.inc"
};

// A resource name, its field and VICE's range (vice/src/sid/sid.h,
// RESIDFP_*_MIN/MAX: VICE's resource setters and its profile parser clamp to
// them) and stock reSIDfp's value (RESIDFP_*_DEFAULT)
template<typename S>
struct Field
{
    const char *name;
    int S::*member;
    int index;          // into an array member, else -1
    int min, max, stock;
};

typedef Field<ChipSettings6581> Field6581;
typedef Field<ChipSettings8580> Field8580;

const Field6581 fields6581[] = {
    { "SidResidFilterC1", &ChipSettings6581::capsC1, -1, -200, 200, 0 },
    { "SidResidFilterC2", &ChipSettings6581::capsC2, -1, -200, 200, 0 },
    { "SidResid6581DacRatio", &ChipSettings6581::dacRatio, -1, 1900, 2600, 2200 },
    { "SidResid6581DacSlope", &ChipSettings6581::dacSlope, -1, 500, 2000, 1000 },
    { "SidResid6581VthOffset", &ChipSettings6581::vthOffset, -1, -500, 500, 0 },
    { "SidResid6581OpampLoad", &ChipSettings6581::opampLoad, -1, 0, 8000, 0 },
    { "SidResid6581LeakLevel", &ChipSettings6581::leak, -1, 0, 4000, 0 },
    { "SidResid6581LeakEnv0", &ChipSettings6581::envLeak, -1, 0, 4000, 1000 },
    { "SidResid6581Snake", &ChipSettings6581::snake, -1, 250, 4000, 1000 },
    { "SidResid6581ResonanceQ", &ChipSettings6581::resonanceQ, -1, 500, 2000, 1000 },
    { "SidResid6581WaveOffset", &ChipSettings6581::waveOffset, -1, 384, 1792, 896 },
    { "SidResid6581DacSaturation", &ChipSettings6581::dacSaturation, -1, 0, 1, 1 },
    { "SidResid6581VoiceRange", &ChipSettings6581::voiceRange, -1, 500, 3000, 1000 },
    { "SidResid6581VoiceDC", &ChipSettings6581::voiceDc, -1, -2000, 2000, 0 },
    { "SidResid6581SummerShift", &ChipSettings6581::summerShift, -1, -1000, 1000, 0 },
    { "SidResid6581SummerSpread", &ChipSettings6581::summerSpread, -1, 0, 2000, 0 },
    { "SidResid6581MixerSpread", &ChipSettings6581::mixerSpread, -1, 0, 2000, 0 },
    // the mixer DC step per voice routed into the filter; nearly the same for every profile
    // (-990..-1150 puts the empty mixer where two measured chips have it)
    { "SidResid6581SwitchDC", &ChipSettings6581::switchDc, -1, -4000, 4000, -1100 },
    { "SidResid6581CurveK0", nullptr, 0, -1000, 1000, 0 },
    { "SidResid6581CurveK1", nullptr, 1, -1000, 1000, 0 },
    { "SidResid6581CurveK2", nullptr, 2, -1000, 1000, 0 },
    { "SidResid6581CurveK3", nullptr, 3, -1000, 1000, 0 },
    { "SidResid6581CurveK4", nullptr, 4, -1000, 1000, 0 },
    { "SidResid6581CurveK5", nullptr, 5, -1000, 1000, 0 },
    { "SidResid6581CurveK6", nullptr, 6, -1000, 1000, 0 },
    { "SidResid6581CurveK7", nullptr, 7, -1000, 1000, 0 },
    { "SidResid6581CurveK8", nullptr, 8, -1000, 1000, 0 },
    { "SidResidResonanceStrength", &ChipSettings6581::resonanceStrength, -1, 250, 4000, 1000 },
    { "SidResid6581OpampGain", &ChipSettings6581::opampGain, -1, 500, 2500, 1000 },
    { "SidResid6581VolumeDiv", &ChipSettings6581::volumeDiv, -1, 600, 1600, 1200 },
    { "SidResid6581OutputStage", &ChipSettings6581::outputStage, -1, 0, 10000, 0 },
    { "SidResid6581OutputBody", &ChipSettings6581::outputBody, -1, 0, 2000, 0 },
    { "SidResid6581FilterCurve", &ChipSettings6581::filterCurve, -1, 0, 1000, 500 },
    { "SidResid6581FilterRange", &ChipSettings6581::filterRange, -1, 0, 1000, 500 },
    { "SidResidCombinedWaveformStrength", &ChipSettings6581::combinedStrength, -1, 0, 2, 1 },
    { "SidResid6581OldCaps", &ChipSettings6581::oldCaps, -1, 0, 1, 0 },
};

const Field8580 fields8580[] = {
    { "SidResid8580FilterCurve", &ChipSettings8580::filterCurve, -1, 0, 1000, 500 },
    { "SidResid8580Resonance", &ChipSettings8580::resonance, -1, 500, 2000, 1000 },
    { "SidResid8580SwitchDC", &ChipSettings8580::switchDc, -1, -500, 500, -205 },
    { "SidResid8580SampleLevel", &ChipSettings8580::sampleLevel, -1, -200, 200, 0 },
};

int &fieldOf(ChipSettings6581 &s, const Field6581 &f)
{
    return f.member != nullptr ? s.*f.member : s.curveKnots[f.index];
}

int &fieldOf(ChipSettings8580 &s, const Field8580 &f)
{
    return s.*f.member;
}

template<typename S, std::size_t N>
S stockOf(const Field<S> (&fields)[N])
{
    S s = S();
    for (const Field<S> &f : fields)
        fieldOf(s, f) = f.stock;
    return s;
}

// As vice-gsync's residfp_parse_profile(): stock first, then each
// "name=value" the string has, clamped; unknown names skipped
template<typename S, std::size_t N>
S parse(const char *values, const Field<S> (&fields)[N])
{
    S s = stockOf(fields);
    const char *p = values;
    while (p != nullptr && *p != '\0')
    {
        const char *end = std::strchr(p, ';');
        const char *eq = std::strchr(p, '=');
        const std::size_t len = end != nullptr ? static_cast<std::size_t>(end - p) : std::strlen(p);
        if (eq != nullptr && static_cast<std::size_t>(eq - p) < len)
        {
            const std::size_t nameLen = static_cast<std::size_t>(eq - p);
            for (const Field<S> &f : fields)
            {
                if (std::strlen(f.name) == nameLen && std::strncmp(f.name, p, nameLen) == 0)
                {
                    int v = std::atoi(eq + 1);
                    fieldOf(s, f) = v < f.min ? f.min : (v > f.max ? f.max : v);
                    break;
                }
            }
        }
        p = end != nullptr ? end + 1 : nullptr;
    }
    return s;
}

template<std::size_t N>
const ChipProfile *find(const ChipProfile (&rows)[N], const char *name)
{
    for (const ChipProfile &row : rows)
    {
        if (std::strcmp(row.name, name) == 0)
            return &row;
    }
    return nullptr;
}

} // namespace

std::size_t chipProfileCount(ChipModel model)
{
    return model == CSG8580 ? sizeof profiles8580 / sizeof profiles8580[0]
                            : sizeof profiles6581 / sizeof profiles6581[0];
}

const ChipProfile &chipProfile(ChipModel model, std::size_t index)
{
    return model == CSG8580 ? profiles8580[index] : profiles6581[index];
}

const ChipProfile *findChipProfile(ChipModel model, const char *name)
{
    if (name == nullptr)
        return nullptr;
    return model == CSG8580 ? find(profiles8580, name) : find(profiles6581, name);
}

ChipSettings6581 stockSettings6581() { return stockOf(fields6581); }
ChipSettings8580 stockSettings8580() { return stockOf(fields8580); }

ChipSettings6581 parseChipSettings6581(const char *values) { return parse(values, fields6581); }
ChipSettings8580 parseChipSettings8580(const char *values) { return parse(values, fields8580); }

// vice-gsync's residfp_init() for a 6581 with its own profile (after
// setChipModel() and input()), then residfp_apply_own_profile() and
// residfp_apply_params(): the same calls in the same order
void applyChipSettings(SID &sid, const ChipSettings6581 &s)
{
    static const CombinedWaveforms combined[3] = { WEAK, AVERAGE, STRONG };

    sid.setFilter6581Curve(s.filterCurve / 1000.0);
    sid.setFilter6581Range(s.filterRange / 1000.0);
    sid.set6581caps(s.oldCaps != 0 ? CAPS2200 : CAPS470);
    sid.setCombinedWaveforms(combined[s.combinedStrength]);

    sid.setFilterResonanceStrength(s.resonanceStrength / 1000.0);
    sid.setFilter6581OpampGain(s.opampGain / 1000.0);
    sid.setFilter6581OutputStage(s.volumeDiv / 100.0, s.outputStage / 1000.0,
                                 s.outputBody / 1000.0);

    sid.setFilterCapacitors(1.0 + s.capsC1 / 1000.0, 1.0 + s.capsC2 / 1000.0);
    sid.setFilter6581DacSlope(s.dacSlope / 1000.0);
    sid.setFilter6581DacRatio(s.dacRatio / 1000.0);
    sid.setFilter6581SnakeScale(s.snake / 1000.0);
    sid.setFilter6581VthOffset(s.vthOffset / 1000.0);
    sid.setFilter6581OpampLoad(s.opampLoad / 1000.0);
    sid.setEnvLeak6581(s.envLeak / 1000.0);     // first: rebuilds the DACs
    sid.setLeak6581(s.leak / 1000.0);
    sid.setFilter6581ResonanceQ(s.resonanceQ / 1000.0);
    sid.setOffset6581Value(static_cast<unsigned int>(s.waveOffset));
    sid.setWaveDacSaturation(s.dacSaturation != 0);
    sid.setFilter6581VoiceRange(s.voiceRange / 1000.0);
    sid.setFilter6581VoiceDC(s.voiceDc / 1000.0);
    sid.setFilter6581SummerShift(s.summerShift / 1000.0);
    sid.setFilter6581SwitchDC(s.switchDc);
    sid.setFilter6581SummerSpread(s.summerSpread / 1000.0);
    sid.setFilter6581MixerSpread(s.mixerSpread / 1000.0);
    double shape[9];
    for (int i = 0; i < 9; i++)
        shape[i] = s.curveKnots[i];
    sid.setFilter6581CurveShape(shape);
}

// vice-gsync's residfp_init() for an 8580
void applyChipSettings(SID &sid, const ChipSettings8580 &s)
{
    sid.setFilter8580Curve(s.filterCurve / 1000.0);
    sid.setFilter8580Resonance(s.resonance / 1000.0);
    sid.setFilter8580SwitchDC(s.switchDc);
    sid.setFilter8580SampleLevel(s.sampleLevel);
}

bool applyChipProfile(SID &sid, const char *name)
{
    const ChipModel model = sid.getChipModel();
    const char *values = "";
    if (name != nullptr && *name != '\0')
    {
        const ChipProfile *profile = findChipProfile(model, name);
        if (profile == nullptr)
            return false;
        values = profile->values;
    }
    if (model == CSG8580)
        applyChipSettings(sid, parseChipSettings8580(values));
    else
        applyChipSettings(sid, parseChipSettings6581(values));
    return true;
}

} // namespace reSIDfp
