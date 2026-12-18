// picosid-grue: core/sidregs.h (the read path's register file) against SidCore::read, the
// residfp semantics: random writes, reads and idle gaps, both chip models. Before each
// access core 0 ages the file by the idle cycles since the last one (in pieces, as the
// packed bus words arrive); voice 3 is current (the firmware refreshes it per batch,
// checked separately as staleness).
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <cstdio>
#include <cstdint>
#include <random>

#include "sidcore.h"
#include "sidregs.h"

namespace
{

int run(reSIDfp::ChipModel model, uint32_t seed, int ops)
{
    picosid::SidCore core;
    core.setChipModel(model);
    core.reset();
    picosid::SidRegs regs;
    regs.init(model == reSIDfp::MOS6581);

    std::mt19937 rng(seed);
    const int32_t ttl = regs.modelTTL;
    int bad = 0, reads = 0, faded = 0;
    for (int i = 0; i < ops && bad < 10; i++)
    {
        // idle gap: mostly short, sometimes around or past the fade time
        int32_t gap;
        switch (rng() % 8)
        {
        case 0: gap = ttl - 4 + int32_t(rng() % 8); break;
        case 1: gap = ttl / 2 - 4 + int32_t(rng() % 8); break;
        case 2: gap = int32_t(rng() % (2 * ttl)); break;
        default: gap = int32_t(rng() % 40); break;
        }
        for (int32_t c = 0; c < gap; c++)
            core.clock();
        // core 0 ages in pieces of up to 32 cycles (one packed word each)
        for (int32_t left = gap; left > 0;)
        {
            const int32_t n = left < 32 ? left : 32;
            regs.age(n);
            left -= n;
        }
        regs.voice3(core.osc3(), core.env3());

        const int reg = int(rng() % 32);
        if (rng() % 3 == 0)
        {
            const uint8_t v = uint8_t(rng());
            // only harmless values to the voices: the test is about the bus value
            core.write(reg, v);
            regs.write(v);
        }
        else
        {
            const uint8_t served = regs.file[reg];
            const uint8_t want = core.read(reg);
            regs.read(reg);
            reads++;
            if (served == 0 && reg < 0x19)
                faded++;
            if (served != want)
            {
                std::printf("  op %d: read $%02x served %02x, residfp %02x\n", i, reg, served, want);
                bad++;
            }
        }
    }
    std::printf("%s seed %u: %d ops, %d reads (%d of a faded bus), %d wrong\n",
                model == reSIDfp::MOS6581 ? "6581" : "8580", seed, ops, reads, faded, bad);
    return bad;
}

} // namespace

int main()
{
    int bad = 0;
    for (uint32_t seed = 1; seed <= 3; seed++)
    {
        bad += run(reSIDfp::MOS6581, seed, 200000);
        bad += run(reSIDfp::CSG8580, seed, 2000);
    }
    std::printf("%s\n", bad ? "FAIL" : "all ok");
    return bad != 0;
}
