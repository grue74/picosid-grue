/*
 * picosid-grue: render the SID core to a WAV file on the PC.
 *
 *   render <out.wav> [6581|8580] [dump]
 *
 * Without a dump, it plays a built-in test: each waveform, pulse width sweep, combined
 * waveforms, hard sync, ring modulation, an ADSR check, and a 4-bit volume digi.
 *
 * The dump is in VICE's "dump" sound device format (see dumpfile.h).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "sidcore.h"
#include "dumpfile.h"

using picosid::PAL_CLOCK;
using picosid::SAMPLE_RATE;
using picosid::Write;
using picosid::TestScript;
using picosid::readDump;
using picosid::writeWav;

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: render <out.wav> [6581|8580] [dump]\n");
        return 2;
    }

    picosid::SidCore sid;
    if (argc > 2 && std::strcmp(argv[2], "8580") == 0)
        sid.setChipModel(reSIDfp::CSG8580);
    sid.reset();

    std::vector<Write> writes;
    if (argc > 3)
    {
        if (!readDump(argv[3], writes))
        {
            std::fprintf(stderr, "can't read %s\n", argv[3]);
            return 1;
        }
    }
    else
        writes = TestScript().writes;

    // Box-filter decimation from the SID clock to 48 kHz (good enough for listening tests).
    std::vector<int16_t> out;
    double acc = 0., next = PAL_CLOCK / SAMPLE_RATE, peak = 0., dcSum = 0.;
    int n = 0;
    uint64_t cycle = 0;
    // the same checksum as the board's bench: float sums over 1000-cycle windows
    float window = 0.f;
    int inWindow = 0;
    double checksum = 0.;
    auto run = [&](uint32_t cycles) {
        for (uint32_t i = 0; i < cycles; i++, cycle++)
        {
            const float o = sid.clock();
            acc += o;
            window += o;
            if (++inWindow == 1000)
            {
                checksum += window;
                window = 0.f;
                inWindow = 0;
            }
            n++;
            if (cycle + 1 >= next)
            {
                const double s = acc / n;
                acc = 0.;
                n = 0;
                next += PAL_CLOCK / SAMPLE_RATE;
                peak = std::fmax(peak, std::fabs(s));
                dcSum += s;
                out.push_back(static_cast<int16_t>(std::lround(std::fmax(-1., std::fmin(1., s)) * 32767.)));
            }
        }
    };
    for (const Write& w : writes)
    {
        run(w.delta);
        sid.write(w.reg, w.value);
    }
    run(static_cast<uint32_t>(PAL_CLOCK / 2));

    if (!writeWav(argv[1], out))
    {
        std::fprintf(stderr, "can't write %s\n", argv[1]);
        return 1;
    }
    std::printf("%s: %zu writes, %.2f s, peak %.3f, mean %.3f, checksum %.6f\n", argv[1], writes.size(),
                out.size() / double(SAMPLE_RATE), peak, dcSum / out.size(), checksum);
    return 0;
}
