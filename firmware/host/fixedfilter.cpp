/*
 * picosid-grue: the fixed-point 6581 filter (firmware/core/pfilter6581) inside the host
 * reference renderer. Its parameters are exported from residfp's model with the chip
 * profile applied, and it replaces Filter::clock in residfp's SID, so the voices, the
 * external filter and the resampler stay the same.
 *
 * check mode: the residfp filter keeps running; before each cycle the fixed filter
 * takes over its state, then both make one step from the same input, and the
 * differences are counted (an exact test of the arithmetic, one step at a time).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include "fixedfilter.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "SID.h"
#include "Filter6581.h"
#include "FilterModelConfig6581.h"
#include "Integrator6581.h"
#include "Voice.h"
#include "picosidexport.h"

extern "C" {
#include "pfilter6581.h"
#include "pfilter8580.h"
}


namespace
{

using reSIDfp::PicosidExport;

std::unique_ptr<pf6581_params> params;
pf6581 filter;
reSIDfp::SID* sid = nullptr;

struct Stat
{
    long long n = 0, nonzero = 0, sumAbs = 0;
    int maxAbs = 0;
    void add(int d)
    {
        n++;
        if (d) nonzero++;
        d = std::abs(d);
        sumAbs += d;
        if (d > maxAbs) maxAbs = d;
    }
} stats[4];
int32_t maxVoice = 0;

// reduced rate (experiment): the filter every div-th cycle with the capacitors' charge
// times div, on the voices point-sampled or averaged over the div cycles; output held
int fixedDiv = 1;
bool fixedAvg = false;
bool fixedCic = false;
int64_t cicI1[3], cicI2[3], cicP1[3], cicP2[3];   // integrators, the comb's delays
int phase = 0;
int32_t acc[3] = {0, 0, 0};
uint16_t held = 0;

void inputs(reSIDfp::Voice* voices, bool callOutput, int32_t v[3], uint8_t env[3])
{
    for (int i = 0; i < 3; i++)
    {
        env[i] = voices[i].envelope()->output();
        if (callOutput)
            voices[i].output();
        v[i] = PicosidExport::lastOutput(voices[i], env[i]);
        if (std::abs(v[i]) > maxVoice) maxVoice = std::abs(v[i]);
    }
}

std::vector<int32_t>* recordTo = nullptr;

static std::FILE* rawFile()
{
    const char* name = std::getenv("PICOSID_RAW_OUT");
    return name ? std::fopen(name, "wb") : nullptr;
}

uint16_t clockFixed(reSIDfp::Voice* voices)
{
    int32_t v[3];
    uint8_t env[3];
    inputs(voices, true, v, env);
    if (recordTo)
    {
        recordTo->push_back(v[0]);
        recordTo->push_back(v[1]);
        recordTo->push_back(v[2]);
        recordTo->push_back(env[0] | env[1] << 8 | env[2] << 16);
    }
    if (fixedDiv == 1)
        return pf6581_clock(&filter, v, env);
    if (fixedCic)
    {
        for (int i = 0; i < 3; i++)
        {
            cicI1[i] += v[i];
            cicI2[i] += cicI1[i];
        }
        if (++phase < fixedDiv)
            return held;
        int32_t y[3];
        const int64_t g = static_cast<int64_t>(fixedDiv) * fixedDiv;
        for (int i = 0; i < 3; i++)
        {
            const int64_t c = cicI2[i] - 2 * cicP1[i] + cicP2[i];
            cicP2[i] = cicP1[i];
            cicP1[i] = cicI2[i];
            y[i] = static_cast<int32_t>((c >= 0 ? c + g / 2 : c - g / 2) / g);
        }
        held = pf6581_clock(&filter, y, env);
        phase = 0;
        return held;
    }
    for (int i = 0; i < 3; i++)
        acc[i] += v[i];
    if (++phase < fixedDiv)
        return held;
    held = fixedAvg ? pf6581_clock_avg(&filter, acc, env) : pf6581_clock(&filter, v, env);
    static std::FILE* const raw = rawFile();   // PICOSID_RAW_OUT=file: the filter's output as the board's output stage gets it
    if (raw)
        std::fwrite(&held, 2, 1, raw);
    acc[0] = acc[1] = acc[2] = 0;
    phase = 0;
    return held;
}

uint16_t clockCheck(reSIDfp::Voice* voices)
{
    PicosidExport::sync(*sid, filter);
    const uint16_t ref = PicosidExport::floatClock(*sid);
    int32_t v[3];
    uint8_t env[3];
    inputs(voices, false, v, env);
    const uint16_t out = pf6581_clock(&filter, v, env);
    int32_t s[3];
    PicosidExport::state(*sid, s);
    stats[0].add(filter.Vhp - s[0]);
    stats[1].add(filter.Vbp - s[1]);
    stats[2].add(filter.Vlp - s[2]);
    stats[3].add(static_cast<int>(out) - ref);
    return ref;
}

void write(int reg, uint8_t value)
{
    pf6581_write(&filter, reg, value);
}

// --- the 8580: the waveform outputs (no envelope) summed over the div cycles, as core 1
std::unique_ptr<pf8580_params> params8580;
pf8580 filter8580;
int32_t wsum[3] = {0, 0, 0};

void waves(reSIDfp::Voice* voices, bool callOutput, int32_t w[3], uint8_t env[3])
{
    for (int i = 0; i < 3; i++)
    {
        env[i] = voices[i].envelope()->output();
        if (callOutput)
            voices[i].output();
        w[i] = PicosidExport::lastWave(voices[i]);
        if (std::abs(w[i]) > maxVoice) maxVoice = std::abs(w[i]);
    }
}

uint16_t clockFixed8580(reSIDfp::Voice* voices)
{
    int32_t w[3];
    uint8_t env[3];
    waves(voices, true, w, env);
    for (int i = 0; i < 3; i++)
        wsum[i] += w[i];
    if (++phase < fixedDiv)
        return held;
    held = pf8580_clock_sum(&filter8580, wsum, env);
    wsum[0] = wsum[1] = wsum[2] = 0;
    phase = 0;
    return held;
}

uint16_t clockCheck8580(reSIDfp::Voice* voices)
{
    PicosidExport::sync8580(*sid, filter8580);
    const uint16_t ref = PicosidExport::floatClock(*sid);
    int32_t w[3];
    uint8_t env[3];
    waves(voices, false, w, env);
    const uint16_t out = pf8580_clock_sum(&filter8580, w, env);
    int32_t s[3];
    PicosidExport::state8580(*sid, s);
    stats[0].add(filter8580.Vhp - s[0]);
    stats[1].add(filter8580.Vbp - s[1]);
    stats[2].add(filter8580.Vlp - s[2]);
    stats[3].add(static_cast<int>(out) - ref);
    return ref;
}

void write8580(int reg, uint8_t value)
{
    pf8580_write(&filter8580, reg, value);
}

bool install8580(reSIDfp::SID& s, bool check, int div)
{
    params8580.reset(new pf8580_params());
    if (!PicosidExport::build8580(s, *params8580, div))
        return false;
    fixedDiv = params8580->rateDiv;
    phase = 0;
    wsum[0] = wsum[1] = wsum[2] = 0;
    sid = &s;
    pf8580_init(&filter8580, params8580.get());
    float osc[4096], env[256];
    PicosidExport::voiceDACs(s, osc, env);
    pf8580_set_env_dac(&filter8580, env);
    PicosidExport::sync8580(s, filter8580);
    reSIDfp::ablation.fixedClock = check ? clockCheck8580 : clockFixed8580;
    reSIDfp::ablation.fixedWrite = write8580;
    return true;
}

} // namespace

namespace picosid
{

bool fixedFilterExport(reSIDfp::SID& s, pf6581_params& p, int div)
{
    return PicosidExport::build(s, p, div);
}

void fixedFilterRecordInputs(std::vector<int32_t>* to)
{
    recordTo = to;
}

void fixedFilterVoiceDACs(reSIDfp::SID& s, float* osc, float* env)
{
    PicosidExport::voiceDACs(s, osc, env);
}

bool fixedFilterInstall(reSIDfp::SID& s, bool check, int div, bool avg, bool cic)
{
    if (s.getChipModel() == reSIDfp::CSG8580)
        return install8580(s, check, div);
    fixedCic = cic;
    for (int i = 0; i < 3; i++)
        cicI1[i] = cicI2[i] = cicP1[i] = cicP2[i] = 0;
    params.reset(new pf6581_params());
    if (!PicosidExport::build(s, *params, div))
        return false;
    fixedDiv = params->rateDiv;
    fixedAvg = avg;
    sid = &s;
    pf6581_init(&filter, params.get());
    PicosidExport::sync(s, filter);
    reSIDfp::ablation.fixedClock = check ? clockCheck : clockFixed;
    reSIDfp::ablation.fixedWrite = write;
    return true;
}

void fixedFilterReport()
{
    if (reSIDfp::ablation.fixedClock != clockCheck
        && reSIDfp::ablation.fixedClock != clockCheck8580)
    {
        std::printf("fixed filter: largest voice input %d (Q15)\n", maxVoice);
        return;
    }
    static const char* names[4] = { "Vhp", "Vbp", "Vlp", "out" };
    std::printf("fixed vs float, one step from the same state (16-bit units):\n");
    for (int i = 0; i < 4; i++)
    {
        const Stat& st = stats[i];
        std::printf("  %s: max |d| %d, mean |d| %.3f, %.2f %% differ\n", names[i], st.maxAbs,
                    st.n ? double(st.sumAbs) / st.n : 0., st.n ? 100. * st.nonzero / st.n : 0.);
    }
    std::printf("  largest voice input %d (Q15)\n", maxVoice);
}

} // namespace picosid
