// picosid-grue: every 8580 chip profile's fixed-filter block from the full residfp model (a
// SID with the profile applied, as refrender), for pfcompare.py --8580 against pfbuild -8.
// Also the same profile through PicosidExport::buildProfile8580 in this full build: it
// must equal the SID's.
//
//   pfref8580 <outdir> [rate divider]
//   <outdir>/<n>.bin: the pf8580_params block, then oscDAC[4096] and envDAC[256] (floats)
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "SID.h"
#include "ChipProfiles.h"
#include "picosidexport.h"

int main(int argc, char** argv)
{
    using namespace reSIDfp;
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: pfref8580 <outdir> [rate divider]\n");
        return 1;
    }
    const std::string out = argv[1];
    const int div = argc > 2 ? std::atoi(argv[2]) : 4;
    FILE* names = std::fopen((out + "/names.txt").c_str(), "w");
    if (!names) { std::perror("names.txt"); return 1; }
    std::unique_ptr<pf8580_params> p(new pf8580_params()), q(new pf8580_params());
    static float osc[4096], env[256], osc2[4096], env2[256];
    int bad = 0;
    for (std::size_t i = 0; i < chipProfileCount(CSG8580); i++)
    {
        const ChipProfile& row = chipProfile(CSG8580, i);
        SID sid;
        sid.setChipModel(CSG8580);
        if (!applyChipProfile(sid, row.name))
            return 1;
        sid.reset();
        *p = pf8580_params();
        if (!PicosidExport::build8580(sid, *p, div))
            return 1;
        PicosidExport::voiceDACs(sid, osc, env);

        const ChipSettings8580 s = parseChipSettings8580(row.values);
        *q = pf8580_params();
        if (!PicosidExport::buildProfile8580(s.filterCurve / 1000.0, s.resonance / 1000.0,
                                             s.switchDc, s.sampleLevel, *q, osc2, env2, div))
            return 1;
        const bool same = std::memcmp(p.get(), q.get(), sizeof(pf8580_params)) == 0
            && std::memcmp(osc, osc2, sizeof osc) == 0 && std::memcmp(env, env2, sizeof env) == 0;
        if (!same)
            bad++;
        std::printf("%-36s SID's and buildProfile8580's: %s\n", row.name, same ? "identical" : "DIFFER");

        std::fprintf(names, "%s\n", row.name);
        FILE* f = std::fopen((out + "/" + std::to_string(i) + ".bin").c_str(), "wb");
        if (!f) { std::perror("bin"); return 1; }
        std::fwrite(p.get(), sizeof(pf8580_params), 1, f);
        std::fwrite(osc, sizeof osc, 1, f);
        std::fwrite(env, sizeof env, 1, f);
        std::fclose(f);
        // the shared instance's resonance follows the last profile: back to nominal
        FilterModelConfig8580::getInstance()->setChipResonance(1.0);
    }
    std::fclose(names);
    return bad ? 1 : 0;
}
