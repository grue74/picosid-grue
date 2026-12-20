/*
 * pvcheck: the flat C voices (core/pvoice.c) against residfp's (SidCore), every cycle.
 *
 *   pvcheck dump <file.dump> [...]     VICE register dumps
 *   pvcheck fuzz <cycles> [seed]        random register writes at random times
 *   pvcheck -b ...                      the same in batches of 3 cycles (pv_clock3)
 *   pvcheck -8 ...                      the 8580 (first, before -b)
 *
 * Compared every cycle, for all three voices: the accumulator, the OSC and ENV read
 * values, the envelope counter, and the voice output (Q15, from the waveform output with
 * SidCore's DAC tables). Stops at the first difference.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "WaveformCalculator.h"
#include "sidcore.h"
#include "pvoice.h"
#include "dumpfile.h"

#ifdef PV_PROFILE
extern "C" uint64_t pv_prof[3][4];
#endif

namespace
{

bool model8580 = false;

struct Checker
{
    std::unique_ptr<picosid::SidCore> core;
    pv_sid pv;
    rc_matrix_t waves, pulldowns;
    uint64_t cycle = 0;
    uint64_t writes = 0;

    Checker()
    {
        core.reset(new picosid::SidCore());
        core->setChipModel(model8580 ? reSIDfp::CSG8580 : reSIDfp::MOS6581);
        core->reset();
        waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
        pulldowns = reSIDfp::WaveformCalculator::buildPulldownTable(
            model8580 ? reSIDfp::CSG8580 : reSIDfp::MOS6581, reSIDfp::AVERAGE);
        pv_init(&pv, model8580 ? 0 : 1, (*waves)[0], (*pulldowns)[0]);
    }

    uint64_t fastBatches = 0, batches = 0;
    uint64_t reasons[14] = {};
    uint64_t general[3] = {};       ///< batches per voice outside waveFast3's plain loop

#ifdef PV_PROFILE
    /// per 20 ms window (-b with PV_PROFILE): single cycles, batches, writes, and per voice
    /// the batches whose oscillator / envelope took the exact code (pv_prof's deltas)
    struct Window
    {
        uint64_t start, singles, batches, writes;
        uint64_t prof[3][4];
    };
    static constexpr uint64_t WINDOW = 19705;
    std::vector<Window> windows;
    Window cur{};
    uint64_t profAt[3][4] = {};
    uint64_t singles = 0;

    void windowCheck()
    {
        if (cycle - cur.start < WINDOW)
            return;
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 4; k++)
            {
                cur.prof[i][k] = pv_prof[i][k] - profAt[i][k];
                profAt[i][k] = pv_prof[i][k];
            }
        windows.push_back(cur);
        cur = Window{};
        cur.start = cycle;
    }

    /// a rough CPU cost per window from the board's per-part numbers (docs/next-steps.md):
    /// pv_clock 368 per cycle, the fast path ~166 per cycle, an exact oscillator part ~+165
    /// per batch and an exact envelope part ~+140 over their fast ones, a write ~150
    static double cost(const Window& w)
    {
        double c = w.singles * 368.0 + w.batches * 3 * 166.0 + w.writes * 150.0;
        for (int i = 0; i < 3; i++)
            c += w.prof[i][0] * 165.0 + w.prof[i][1] * 140.0 + w.prof[i][3] * 80.0;
        return c / (w.singles + 3.0 * w.batches);     // per SID cycle
    }

    void printWindows() const
    {
        uint64_t tot[3][4] = {}, sing = 0, bat = 0;
        for (const Window& w : windows)
        {
            sing += w.singles;
            bat += w.batches;
            for (int i = 0; i < 3; i++)
                for (int k = 0; k < 4; k++)
                    tot[i][k] += w.prof[i][k];
        }
        std::printf("  single cycles %.2f%%; exact batches per voice (osc / env / env frozen / osc shift):",
                    100.0 * sing / (sing + 3.0 * bat));
        for (int i = 0; i < 3; i++)
            std::printf(" v%d %.1f/%.1f/%.1f/%.1f%%", i + 1, 100.0 * tot[i][0] / bat,
                        100.0 * tot[i][1] / bat, 100.0 * tot[i][2] / bat, 100.0 * tot[i][3] / bat);
        std::printf("\n");
        std::vector<Window> sorted = windows;
        std::sort(sorted.begin(), sorted.end(),
                  [](const Window& a, const Window& b) { return cost(a) > cost(b); });
        double avg = 0;
        for (const Window& w : windows)
            avg += cost(w);
        avg /= windows.empty() ? 1 : windows.size();
        std::printf("  est. CPU cycles per SID cycle: average %.0f; worst 20 ms windows:\n", avg);
        for (size_t j = 0; j < sorted.size() && j < 8; j++)
        {
            const Window& w = sorted[j];
            const double n = w.singles + 3.0 * w.batches;
            std::printf("   %6.2f s: %.0f  writes %llu, singles %.1f%%, exact osc %.0f/%.0f/%.0f%% env %.0f/%.0f/%.0f%%\n",
                        w.start / 985248.0, cost(w), (unsigned long long)w.writes,
                        100.0 * w.singles / n, 300.0 * w.prof[0][0] / n, 300.0 * w.prof[1][0] / n,
                        300.0 * w.prof[2][0] / n, 300.0 * w.prof[0][1] / n,
                        300.0 * w.prof[1][1] / n, 300.0 * w.prof[2][1] / n);
        }
    }
#define WINDOW_COUNT(field) (cur.field++, windowCheck())
#else
#define WINDOW_COUNT(field) ((void)0)
#endif


    void printReasons() const
    {
        static const char* names[14] = { "8580", "sync", "ring0", "test", "shift pipeline",
            "noise combined", "bit 19", "floating fade", "new exp period", "state pipeline",
            "env pipeline", "exp pipeline", "reset lfsr", "lfsr match" };
        std::printf("  slow because (share of batches):");
        for (int b = 0; b < 14; b++)
            if (reasons[b])
                std::printf(" %s %.1f%%,", names[b], 100.0 * reasons[b] / batches);
        std::printf("\n  outside the plain wave loop: voice 1 %.1f%%, voice 2 %.1f%%, voice 3 %.1f%%\n",
                    100.0 * general[0] / batches, 100.0 * general[1] / batches,
                    100.0 * general[2] / batches);
    }

    bool step()
    {
        uint16_t w[3];
        uint8_t pe[3];
        pv_clock(&pv, w, pe);
        const bool ok = compare(w, pe, true);
        WINDOW_COUNT(singles);
        return ok;
    }

    /// three cycles with pv_clock3: the outputs every cycle, the state after the third
    bool step3()
    {
        uint16_t w[3][3];
        uint8_t pe[3][3];
        const int why = pv_slow_reasons(&pv);
        // waveFast3's plain loop: a waveform, no test bit, no pulldown, no MSB pulldown
        for (int i = 0; i < 3; i++)
        {
            const pv_voice& p = pv.v[i];
            if (!(p.waveform != 0 && !p.test && p.pulldown == NULL
                  && !(p.msbPulldown && p.waveform != 2)))
                general[i]++;
        }
        for (int b = 0; b < 14; b++)
            if (why & (1 << b))
                reasons[b]++;
        fastBatches += pv_clock3(&pv, w, pe);
        batches++;
        for (int k = 0; k < 3; k++)
            if (!compare(w[k], pe[k], k == 2))
                return false;
        WINDOW_COUNT(batches);
        return true;
    }

    bool compare(const uint16_t w[3], const uint8_t pe[3], bool state)
    {
        int32_t v[3];
        uint8_t e[3];
        core->clockVoices(v, e);
        cycle++;
        const float* osc = core->oscDACTable();
        const float* env = core->envDACTable();
        for (int i = 0; i < 3; i++)
        {
            const pv_voice& p = pv.v[i];
            const float x = osc[w[i]] * env[pe[i]] * 32768.f;
            const int32_t q = static_cast<int32_t>(x + (x >= 0.f ? 0.5f : -0.5f));
            const bool ok = (!state || (core->accumulator(i) == p.acc
                                        && core->oscOf(i) == static_cast<uint8_t>(p.osc3 >> 4)
                                        && core->env3Of(i) == p.env3))
                && e[i] == pe[i]
                && v[i] == q;
            if (!ok)
            {
                std::printf("DIFFER at cycle %llu (after %llu writes), voice %d:\n"
                            "  residfp acc %06x osc %02x env3 %02x env %02x out %d\n"
                            "  pvoice  acc %06x osc %02x env3 %02x env %02x out %d (wave %03x, "
                            "waveform %x)\n",
                            (unsigned long long)cycle, (unsigned long long)writes, i,
                            core->accumulator(i), core->oscOf(i), core->env3Of(i), e[i], v[i],
                            p.acc, p.osc3 >> 4, p.env3, pe[i], q, w[i], p.waveform);
                return false;
            }
        }
        return true;
    }

    /// n cycles: in batches of 3 (pv_clock3) while 3 are left, if batch
    bool run(uint32_t n, bool batch)
    {
        if (batch)
            for (; n >= 3; n -= 3)
                if (!step3())
                    return false;
        for (; n > 0; n--)
            if (!step())
                return false;
        return true;
    }

    void write(int reg, uint8_t value)
    {
        core->write(reg, value);
        pv_write(&pv, reg, value);
        writes++;
#ifdef PV_PROFILE
        cur.writes++;
#endif
    }
};

uint64_t rng = 88172645463325252ull;
uint32_t rnd()
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return static_cast<uint32_t>(rng >> 11);
}

/// A random register write, biased towards what exercises the rare paths: control
/// registers with any waveform, test and sync/ring bits; small and large frequencies;
/// ADSR values of all kinds.
void randomWrite(Checker& c)
{
    const int voice = rnd() % 3;
    const uint32_t k = rnd() % 100;
    int reg;
    uint8_t value;
    if (k < 35)
    {
        reg = voice * 7 + 4;
        value = static_cast<uint8_t>(rnd());
        if (rnd() % 4)
            value &= ~0x08;     // the test bit set less often
    }
    else if (k < 55)
    {
        reg = voice * 7 + (rnd() % 2);
        const uint32_t m = rnd() % 4;
        value = static_cast<uint8_t>(m == 0 ? 0 : m == 1 ? rnd() % 4 : rnd());
    }
    else if (k < 65)
    {
        reg = voice * 7 + 2 + (rnd() % 2);
        value = static_cast<uint8_t>(rnd());
    }
    else if (k < 95)
    {
        reg = voice * 7 + 5 + (rnd() % 2);
        value = static_cast<uint8_t>(rnd());
    }
    else
    {
        reg = 0x15 + rnd() % 4;
        value = static_cast<uint8_t>(rnd());
    }
    c.write(reg, value);
}

/// cycles to the next write: mostly short (pipelines, delay bug), sometimes long (fades)
uint32_t randomDelta()
{
    const uint32_t k = rnd() % 10000;
    if (k < 4500) return 1 + rnd() % 8;
    if (k < 9000) return 1 + rnd() % 200;
    if (k < 9995) return 1 + rnd() % 5000;
    return 1 + rnd() % 3000000;     // the floating DAC and shift register fades
}

} // namespace

int main(int argc, char** argv)
{
    if (argc > 1 && std::strcmp(argv[1], "-8") == 0)
    {
        model8580 = true;
        argv++;
        argc--;
    }
    // "-b": in batches of 3 cycles (pv_clock3)
    bool batch = false;
    if (argc > 1 && std::strcmp(argv[1], "-b") == 0)
    {
        batch = true;
        argv++;
        argc--;
    }
    if (argc >= 3 && std::strcmp(argv[1], "dump") == 0)
    {
        for (int a = 2; a < argc; a++)
        {
            std::vector<picosid::Write> writes;
            if (!picosid::readDump(argv[a], writes))
            {
                std::fprintf(stderr, "can't read %s\n", argv[a]);
                return 2;
            }
            Checker c;
            bool ok = true;
            for (const picosid::Write& w : writes)
            {
                ok = c.run(w.delta, batch);
                if (!ok)
                    break;
                c.write(w.reg, w.value);
            }
            std::printf("%s: %llu cycles, %llu writes: %s", argv[a],
                        (unsigned long long)c.cycle, (unsigned long long)c.writes,
                        ok ? "identical" : "DIFFER");
            if (batch)
                std::printf(" (%.1f%% of the voice parts on the fast path)",
                            100.0 * c.fastBatches / (6.0 * (c.batches ? c.batches : 1)));
            std::printf("\n");
            if (batch)
                c.printReasons();
#ifdef PV_PROFILE
            if (batch)
                c.printWindows();
#endif
            if (!ok)
                return 1;
        }
        return 0;
    }
    if (argc >= 3 && std::strcmp(argv[1], "fuzz") == 0)
    {
        const uint64_t cycles = std::strtoull(argv[2], nullptr, 10);
        if (argc > 3)
            rng = std::strtoull(argv[3], nullptr, 10) | 1;
        Checker c;
        while (c.cycle < cycles)
        {
            if (!c.run(randomDelta(), batch))
                return 1;
            randomWrite(c);
        }
        std::printf("fuzz: %llu cycles, %llu writes: identical", (unsigned long long)c.cycle,
                    (unsigned long long)c.writes);
        if (batch)
            std::printf(" (%.1f%% of the voice parts on the fast path)",
                        100.0 * c.fastBatches / (6.0 * (c.batches ? c.batches : 1)));
        std::printf("\n");
        return 0;
    }
    std::fprintf(stderr, "usage: pvcheck dump <file.dump> [...] | pvcheck fuzz <cycles> [seed]\n");
    return 2;
}
