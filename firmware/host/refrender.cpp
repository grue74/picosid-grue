/*
 * picosid-grue: the reference. Renders a register dump through the full residfp-grue model
 * (filter, distortion, chip profiles, external filter, sinc resampling) to a WAV file.
 *
 *   refrender [switches] <dump> <out.wav> [6581|8580] ["profile name"] [seconds]
 *   refrender --list
 *
 * Ablation switches (residfp/src/PicosidAblation.h), each removing one feature:
 *   --no-summer-spread  --no-mixer-spread  --no-opamp-load  --fast-solve  --float-spread
 *   --filter-div N      the filter every Nth cycle
 *   --table-step N      the 6581 filter's 64K tables N times coarser (linear interpolation)
 *   --fixed-filter      the fixed-point 6581 filter (firmware/core/pfilter6581) in its place
 *   --fixed-div N       (with --fixed-filter) the filter every Nth cycle, output held
 *   --fixed-avg         ... on the voices averaged over the N cycles (else point-sampled)
 *   --fixed-check       both filters, one step at a time from the same state: prints the
 *                       differences (the output is the residfp filter's)
 *
 * The dump is VICE's "dump" sound device format (one write per line, all decimal:
 * <cycles since the previous write> <register> <value>), made e.g. with
 *   vsid -sounddev dump -soundarg tune.dump -limitcycles 29557440 -warp tune.sid
 * Writes to registers above $1f (a second SID) are ignored.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "SID.h"
#include "ChipProfiles.h"

#include "dumpfile.h"
#include "fixedfilter.h"

int main(int argc, char** argv)
{
    using namespace reSIDfp;

    if (argc == 2 && std::strcmp(argv[1], "--list") == 0)
    {
        for (ChipModel m : {MOS6581, CSG8580})
            for (std::size_t i = 0; i < chipProfileCount(m); i++)
                std::printf("%s\n", chipProfile(m, i).name);
        return 0;
    }
    // the ablation switches, anywhere on the command line
    int tableStep = 1;
    const char* extraValues = nullptr;    // --set "Resource=value;...": over the profile's
    int fixedMode = 0;   // 1 = fixed filter, 2 = check
    int fixedDiv = 1;
    bool fixedAvg = false;
    bool fixedCic = false;
    {
        int n = 1;
        for (int i = 1; i < argc; i++)
        {
            const char* a = argv[i];
            if (!std::strcmp(a, "--no-summer-spread")) ablation.noSummerSpread = true;
            else if (!std::strcmp(a, "--no-mixer-spread")) ablation.noMixerSpread = true;
            else if (!std::strcmp(a, "--no-opamp-load")) ablation.noOpampLoad = true;
            else if (!std::strcmp(a, "--fast-solve")) ablation.fastSolve = true;
            else if (!std::strcmp(a, "--float-spread")) ablation.floatSpread = true;
            else if (!std::strcmp(a, "--time-filter")) ablation.timeFilter = true;
            else if (!std::strcmp(a, "--fixed-filter")) fixedMode = 1;
            else if (!std::strcmp(a, "--fixed-check")) fixedMode = 2;
            else if (!std::strcmp(a, "--fixed-div") && i + 1 < argc) fixedDiv = std::atoi(argv[++i]);
            else if (!std::strcmp(a, "--fixed-avg")) fixedAvg = true;
            else if (!std::strcmp(a, "--fixed-cic")) fixedCic = true;
            else if (!std::strcmp(a, "--filter-div") && i + 1 < argc) ablation.filterDivider = std::atoi(argv[++i]);
            else if (!std::strcmp(a, "--table-step") && i + 1 < argc) tableStep = std::atoi(argv[++i]);
            else if (!std::strcmp(a, "--set") && i + 1 < argc) extraValues = argv[++i];
            else argv[n++] = argv[i];
        }
        argc = n;
    }

    if (argc < 3)
    {
        std::fprintf(stderr, "usage: refrender <dump> <out.wav> [6581|8580] [\"profile\"] [seconds]\n"
                             "       refrender --list\n");
        return 2;
    }

    std::vector<picosid::Write> writes;
    if (!picosid::readDump(argv[1], writes))
    {
        std::fprintf(stderr, "can't read %s\n", argv[1]);
        return 1;
    }
    const bool is8580 = argc > 3 && std::strcmp(argv[3], "8580") == 0;
    const char* profile = argc > 4 ? argv[4] : nullptr;
    const double seconds = argc > 5 ? std::atof(argv[5]) : 0.;

    SID sid;
    sid.setChipModel(is8580 ? CSG8580 : MOS6581);
    if (profile && *profile && !applyChipProfile(sid, profile))
    {
        std::fprintf(stderr, "no %s profile \"%s\" (refrender --list)\n", is8580 ? "8580" : "6581", profile);
        return 1;
    }
    if (extraValues)
    {
        const ChipProfile* p = profile && *profile ? findChipProfile(sid.getChipModel(), profile) : nullptr;
        const std::string v = std::string(p ? p->values : "") + ";" + extraValues;
        if (is8580)
            applyChipSettings(sid, parseChipSettings8580(v.c_str()));
        else
            applyChipSettings(sid, parseChipSettings6581(v.c_str()));
    }
    if (tableStep > 1 && !is8580)
        sid.picosidDecimateTables(tableStep);
    sid.setSamplingParameters(picosid::PAL_CLOCK, RESAMPLE, picosid::SAMPLE_RATE);
    sid.reset();
    if (fixedMode && !picosid::fixedFilterInstall(sid, fixedMode == 2, fixedDiv, fixedAvg, fixedCic))
    {
        std::fprintf(stderr, "the fixed filter is for the 6581 only\n");
        return 1;
    }

    std::vector<int16_t> out;
    std::vector<int16_t> buf(65536);
    const uint64_t limit = seconds > 0. ? static_cast<uint64_t>(seconds * picosid::PAL_CLOCK) : UINT64_MAX;
    uint64_t cycle = 0;
    auto run = [&](uint64_t cycles) {
        while (cycles > 0 && cycle < limit)
        {
            const unsigned int n = static_cast<unsigned int>(std::min<uint64_t>({cycles, 20000, limit - cycle}));
            const int s = sid.clock(n, buf.data());
            out.insert(out.end(), buf.begin(), buf.begin() + s);
            cycles -= n;
            cycle += n;
        }
    };
    for (const picosid::Write& w : writes)
    {
        run(w.delta);
        if (cycle >= limit)
            break;
        sid.write(w.reg, w.value);
    }
    run(static_cast<uint64_t>(picosid::PAL_CLOCK / 2));

    if (!picosid::writeWav(argv[2], out))
    {
        std::fprintf(stderr, "can't write %s\n", argv[2]);
        return 1;
    }
    std::printf("%s: %s%s%s, %zu writes, %.2f s\n", argv[2], is8580 ? "8580" : "6581",
                profile ? ", " : "", profile ? profile : "", writes.size(),
                out.size() / double(picosid::SAMPLE_RATE));
    if (ablation.timeFilter && ablation.filterCalls)
        std::printf("filter: %.1f host cycles per call (%llu calls)\n",
                    double(ablation.filterTicks) / ablation.filterCalls, ablation.filterCalls);
    if (fixedMode)
        picosid::fixedFilterReport();
    return 0;
}
