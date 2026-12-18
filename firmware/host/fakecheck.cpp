/*
 * picosid-grue: core/fake3.h against the voice code (pvoice, itself checked against residfp
 * by pvcheck): random voice 3 settings, the test bit held, released, then OSC3 for 64
 * cycles; and the 1541 Ultimate player's detection values.
 *
 *   fakecheck [cases]
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "WaveformCalculator.h"
#include "pvoice.h"
#include "fake3.h"

namespace
{

int run(int is6581, long cases)
{
    const auto waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
    const auto pulldowns = reSIDfp::WaveformCalculator::buildPulldownTable(
        is6581 ? reSIDfp::MOS6581 : reSIDfp::CSG8580, reSIDfp::AVERAGE);
    const int16_t* wt = (*waves)[0];
    const int16_t* pt = (*pulldowns)[0];
    std::mt19937 rng(is6581 ? 1 : 2);
    long covered = 0, wrong = 0, cycles = 0;
    uint16_t w[3];
    uint8_t e[3];
    for (long c = 0; c < cases; c++)
    {
        pv_sid pv;
        pv_init(&pv, is6581, wt, pt);
        fake3 f = {};
        auto wr = [&](int reg, uint8_t v) {
            pv_write(&pv, reg, v);
            return fake3_write(&f, reg, v, is6581, wt, pt);
        };
        // some history first: voice 3 running
        if (rng() & 1)
        {
            wr(0x0e, rng()); wr(0x0f, rng()); wr(0x10, rng()); wr(0x11, rng());
            wr(0x12, rng() & 0xf7);
            for (int k = rng() % 3000; k > 0; k--)
                pv_clock(&pv, w, e);
        }
        // the test bit, the registers (some small frequencies), held for a while
        wr(0x12, (rng() & 0xf7) | 0x08);
        const uint32_t fr = (rng() % 4 == 0) ? rng() % 0x400 : rng() & 0xffff;
        wr(0x0e, fr & 0xff); wr(0x0f, fr >> 8);
        wr(0x10, rng()); wr(0x11, rng());
        for (int k = 1 + rng() % 20; k > 0; k--)
            pv_clock(&pv, w, e);
        // the release: tri/saw/pulse and their combinations, sometimes ring or gate bits
        const uint8_t ctrl = static_cast<uint8_t>(((1 + rng() % 7) << 4) | (rng() & 0x05));
        if (!wr(0x12, ctrl))
            continue;
        covered++;
        for (uint32_t n = 1; n <= 64; n++)
        {
            pv_clock(&pv, w, e);
            cycles++;
            if (n == 1)
                continue;       // unreadable: the 6502 fetches an opcode after a write
            const uint8_t want = pv_osc3(&pv), got = fake3_osc3(&f, n);
            if (want != got)
            {
                if (wrong < 8)
                    std::printf("  %s: ctrl %02x freq %04x pw %03x, cycle %u: voice %02x, fake %02x\n",
                                is6581 ? "6581" : "8580", ctrl, f.freq, f.pw, n, want, got);
                wrong++;
                break;
            }
        }
    }
    std::printf("%s: %ld releases covered of %ld, %ld cycles, %ld wrong\n", is6581 ? "6581" : "8580",
                covered, cases, cycles, wrong);

    // the 1541 Ultimate player's detection: $d412 = $48, $d40f = $48, $d412 = $24; OSC3
    // 4 cycles after (6581: 1, 8580: 0) and 14 cycles after (3)
    {
        fake3 f = {};
        fake3_write(&f, 0x12, 0x48, is6581, wt, pt);
        fake3_write(&f, 0x0f, 0x48, is6581, wt, pt);
        fake3_write(&f, 0x12, 0x24, is6581, wt, pt);
        const int a = fake3_osc3(&f, 4), b = fake3_osc3(&f, 14);
        const int ok = a == (is6581 ? 1 : 0) && b == 3;
        std::printf("%s: detection reads %d, %d: %s\n", is6581 ? "6581" : "8580", a, b, ok ? "ok" : "WRONG");
        if (!ok)
            wrong++;
    }
    return wrong == 0;
}

} // namespace

int main(int argc, char** argv)
{
    const long cases = argc > 1 ? std::atol(argv[1]) : 200000;
    const bool ok = run(1, cases) & run(0, cases);
    std::printf("%s\n", ok ? "all ok" : "FAILED");
    return ok ? 0 : 1;
}
