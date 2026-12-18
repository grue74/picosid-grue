// picosid-grue: see pfprofile.h. Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include "pfprofile.h"

#include <memory>

#include "picosidexport.h"
#include "ChipProfiles.h"

#ifndef RESIDFP_SAMPLED
#error "pfprofile builds residfp in RESIDFP_SAMPLED mode"
#endif

namespace
{
/// the 6581 profiles before the 8580s in the numbering (the protocol's 0-24)
constexpr int FIRST_6581 = 25;

int first6581()
{
    const int n = pf_profile6581_count();
    return n < FIRST_6581 ? n : FIRST_6581;
}

/// a profile number's index in residfp's 6581 list (-1: an 8580's, or none)
int index6581(int index)
{
    if (index < 0 || index >= pf_profile_count())
        return -1;
    if (index < first6581())
        return index;
    if (index < first6581() + pf_profile8580_count())
        return -1;
    return index - pf_profile8580_count();
}
} // namespace

int pf_profile6581_count(void)
{
    return static_cast<int>(reSIDfp::chipProfileCount(reSIDfp::MOS6581));
}

int pf_profile_count(void)
{
    return pf_profile6581_count() + pf_profile8580_count();
}

int pf_profile8580_index(int index)
{
    const int k = index - first6581();
    return k >= 0 && k < pf_profile8580_count() ? k : -1;
}

bool pf_profile_is8580(int index)
{
    return pf_profile8580_index(index) >= 0;
}

const char* pf_profile_name(int index)
{
    if (pf_profile_is8580(index))
        return pf_profile8580_name(pf_profile8580_index(index));
    const int k = index6581(index);
    if (k < 0)
        return nullptr;
    return reSIDfp::chipProfile(reSIDfp::MOS6581, static_cast<std::size_t>(k)).name;
}

int pf_profile8580_count(void)
{
    return static_cast<int>(reSIDfp::chipProfileCount(reSIDfp::CSG8580));
}

const char* pf_profile8580_name(int index)
{
    if (index < 0 || index >= pf_profile8580_count())
        return nullptr;
    return reSIDfp::chipProfile(reSIDfp::CSG8580, static_cast<std::size_t>(index)).name;
}

bool pf_build_profile8580(int index, pf8580_params* p, float oscDAC[4096], float envDAC[256], int rateDiv)
{
    if (pf_profile8580_name(index) == nullptr)
        return false;
    const reSIDfp::ChipProfile& row = reSIDfp::chipProfile(reSIDfp::CSG8580, static_cast<std::size_t>(index));
    const reSIDfp::ChipSettings8580 s = reSIDfp::parseChipSettings8580(row.values);
    // as applyChipSettings(SID&, ChipSettings8580)
    return reSIDfp::PicosidExport::buildProfile8580(s.filterCurve / 1000.0, s.resonance / 1000.0,
                                                   s.switchDc, s.sampleLevel, *p, oscDAC, envDAC,
                                                   rateDiv);
}

void reSIDfp_sampledProgress(void (*progress)())
{
    reSIDfp::sampledProgress = progress;
}

int pf_profile_combined(int index)
{
    if (index6581(index) < 0)
        return 1;
    const reSIDfp::ChipProfile& row = reSIDfp::chipProfile(reSIDfp::MOS6581,
                                                           static_cast<std::size_t>(index6581(index)));
    return reSIDfp::parseChipSettings6581(row.values).combinedStrength;
}

bool pf_build_profile(int index, pf6581_params* p, float oscDAC[4096], float envDAC[256], int rateDiv)
{
    const char* name = pf_profile_name(index);
    if (name == nullptr || pf_profile_is8580(index))
        return false;
    // the op-amp tables straight into p: the sampled layout is the parameter block's
    // (the mixer's one-entry segment 0 at mixer[1]; the exporter copies it to mixer[0])
    reSIDfp::FilterModelConfig::nextTables = { p->summer, p->mixer + 1, p->volume[0], p->resonance[0] };
    // the op-amp tables once, after all the settings (the setters would rebuild them as they
    // go: 187K entries instead of 84K)
    reSIDfp::FilterModelConfig6581::deferTables = true;
    std::unique_ptr<reSIDfp::SID> sid(new reSIDfp::SID(true));
    sid->setChipModel(reSIDfp::MOS6581);
    const bool applied = reSIDfp::applyChipProfile(*sid, name);
    reSIDfp::FilterModelConfig6581::deferTables = false;
    if (!applied)
        return false;
    reSIDfp::PicosidExport::buildTables(*sid);
    sid->reset();
    if (!reSIDfp::PicosidExport::build(*sid, *p, rateDiv))
        return false;
    reSIDfp::PicosidExport::voiceDACs(*sid, oscDAC, envDAC);
    return true;
}
