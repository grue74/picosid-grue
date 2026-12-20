// pipecheck: core 0's pipeline (sidpipe.h, as the picosid firmware runs it) on the host,
// with the fixed filter as core 1 runs it. The filter's step outputs must hash to the
// filter bench's (FB_STEP_HASH in firmware/picosid/gen/expected.h, from pfexport).
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <cstring>
#define SIDPIPE_COUNT 1
#include <vector>

#include "WaveformCalculator.h"
#include "testscript.h"
#include "sidpipe.h"
#include "pfilter6581_fpu.h"
extern "C" {
#include "pfilter8580.h"
}
#include <memory>
#include <string>
#include "dumpfile.h"
#include "framering.h"
#include "expected.h"

extern "C" const uint32_t pfParamsWords[];
extern "C" const float pfOscDAC[4096];
extern "C" const float pfEnvDAC[256];
namespace picosid
{
extern const size_t benchDumpCount;
extern const Write benchDump[];
}

struct FilterSink
{
    pf6581 f;
    const pf6581_params* params;
    bool sum = false;               // pf6581_clock_sum (the integer hand-off), else _avg
    uint32_t hash = 2166136261u;
    std::vector<uint16_t> out;

    void frame(const int32_t v[3], const uint8_t env[3])
    {
        uint32_t x = sum ? pf6581_clock_sum_fpu(&f, v, env) : pf6581_clock_avg_fpu(&f, v, env);
        out.push_back(static_cast<uint16_t>(x));
        for (int i = 0; i < 4; i++)
        {
            hash = (hash ^ (x & 0xff)) * 16777619u;
            x >>= 8;
        }
    }
    void write(int reg, uint8_t value) { pf6581_write_fpu(&f, reg, value); }
    void config(int, uint8_t) {}
    void reset() { pf6581_init_fpu(&f, params); }
};

template <bool Float>
void run(FilterSink& sink, rc_matrix_t waves, rc_matrix_t pulldowns, bool packed = false)
{
    sink.params = reinterpret_cast<const pf6581_params*>(pfParamsWords);
    pf6581_init_fpu(&sink.f, sink.params);
    pf6581_set_env_dac_fpu(&sink.f, pfEnvDAC);
    sink.sum = !Float;
    static picosid::VoicePipe<FilterSink, Float> pipe;
    pipe.init(&sink, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], sink.params->rateDiv);
    pipe.reset();
    if (packed)
        picosid::feedDumpPacked(pipe, picosid::benchDump, picosid::benchDumpCount);
    else
        picosid::feedDump(pipe, picosid::benchDump, picosid::benchDumpCount);
    std::printf("%s pipe%s: %.1f%% of the cycles by pv_clock3\n", Float ? "float" : "integer",
                packed ? " (packed words)" : "",
                100. * pipe.cycles3 / double(pipe.cycles3 + pipe.cycles1));
}

// a profile switch's table swap (VoicePipe::setTables, pv_set_pulldowns) halfway through:
// mode 0 none, 1 to an identical copy of the pulldowns (must not change a step), 2 to a
// copy with every entry changed (must, if the dump uses combined waveforms after the swap)
uint32_t swapRun(rc_matrix_t waves, rc_matrix_t pulldowns, int mode, const picosid::Write* w, size_t n)
{
    static FilterSink sink;
    sink = FilterSink();
    sink.params = reinterpret_cast<const pf6581_params*>(pfParamsWords);
    pf6581_init_fpu(&sink.f, sink.params);
    pf6581_set_env_dac_fpu(&sink.f, pfEnvDAC);
    sink.sum = true;
    static picosid::VoicePipe<FilterSink, false> pipe;
    pipe.init(&sink, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], sink.params->rateDiv);
    pipe.reset();
    static int16_t copy[5 * 4096];
    std::memcpy(copy, (*pulldowns)[0], sizeof copy);
    if (mode == 2)
        for (int i = 0; i < 5 * 4096; i++)
            copy[i] = static_cast<int16_t>(copy[i] ^ 0x100);
    const size_t half = n / 2;
    picosid::feedDump(pipe, w, half);
    if (mode != 0)
        pipe.setTables(pfOscDAC, pfEnvDAC, copy);
    picosid::feedDump(pipe, w + half, n - half);
    return sink.hash;
}

const char* swapCheck(rc_matrix_t waves, rc_matrix_t pulldowns, const picosid::Write* w, size_t n, int& bad)
{
    const uint32_t h0 = swapRun(waves, pulldowns, 0, w, n), h1 = swapRun(waves, pulldowns, 1, w, n),
                   h2 = swapRun(waves, pulldowns, 2, w, n);
    if (h1 != h0)
    {
        bad++;
        return "WRONG";
    }
    return h2 != h0 ? "ok" : "ok (unused)";
}

// the load per dump: how the integer pipe (packed words) clocks each one
int loads(int argc, char** argv, rc_matrix_t waves, rc_matrix_t pulldowns)
{
    int bad = 0;
    std::printf("%-34s %8s %10s %9s %9s  %s\n", "dump", "writes", "per 1000", "batched", "fast",
                "table swap");
    for (int i = 0; i < argc; i++)
    {
        std::vector<picosid::Write> w;
        if (!picosid::readDump(argv[i], w))
            continue;
        static FilterSink sink;
        sink.params = reinterpret_cast<const pf6581_params*>(pfParamsWords);
        sink.out.clear();
        pf6581_init_fpu(&sink.f, sink.params);
        pf6581_set_env_dac_fpu(&sink.f, pfEnvDAC);
        sink.sum = true;
        static picosid::VoicePipe<FilterSink, false> pipe;
        pipe.init(&sink, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], sink.params->rateDiv);
        pipe.cycles3 = pipe.cycles1 = pipe.fastParts = 0;
        pipe.reset();
        picosid::feedDumpPacked(pipe, w.data(), w.size());
        const double cyc = double(pipe.cycles3 + pipe.cycles1);
        std::printf("%-34s %8zu %10.2f %8.2f%% %8.1f%%  %s\n", argv[i], w.size(), 1000. * w.size() / cyc,
                    100. * pipe.cycles3 / cyc, 100. * pipe.fastParts / (2. * pipe.cycles3),
                    swapCheck(waves, pulldowns, w.data(), w.size(), bad));
    }
    return bad;
}

// the lossy ring (framering.h) with a consumer that stalls longer than the ring lasts
struct SimShared
{
    static constexpr uint32_t SIZE = 2048;
    picosid::RingEntry ring[SIZE];
    volatile uint32_t head = 0, tail = 0;
    static void barrier() {}
    void waitForSpace() {}
};

uint32_t stallFrames = 3000;           // per 40000 frames

struct LossySink : picosid::RingProducer<SimShared::SIZE, SimShared>
{
    pf6581 f;                           // core 1's filter
    const pf6581_params* params;
    uint8_t applied[4] = {0, 0, 0, 0};  // the registers core 1 has applied
    uint64_t frames = 0, consumed = 0, mismatches = 0, resyncs = 0, catchUps = 0;

    void consume(uint32_t n)
    {
        while (n-- && sh->tail != sh->head)
        {
            const picosid::RingEntry& e = sh->ring[sh->tail % SimShared::SIZE];
            switch (e.kind)
            {
            case picosid::RK_FRAME: pf6581_clock_sum_fpu(&f, e.v, e.b); consumed++; break;
            case picosid::RK_WRITE: pf6581_write_fpu(&f, e.b[0], e.b[1]); applied[e.b[0] - 0x15] = e.b[1]; break;
            case picosid::RK_RESET: pf6581_init_fpu(&f, params); applied[0] = applied[1] = applied[2] = applied[3] = 0; break;
            case picosid::RK_RESYNC:
                resyncs++;
                if (e.v[0] & 1)
                    pf6581_init_fpu(&f, params);
                for (int k = 0; k < 4; k++)
                {
                    applied[k] = k < 3 ? e.b[k] : static_cast<uint8_t>(e.v[1]);
                    pf6581_write_fpu(&f, 0x15 + k, applied[k]);
                }
                break;
            }
            sh->tail = sh->tail + 1;
        }
        if (sh->tail == sh->head && !dirty)
        {
            catchUps++;
            for (int k = 0; k < 4; k++)
                mismatches += applied[k] != shadow[k];
        }
    }
    void frame(const int32_t v[3], const uint8_t env[3])
    {
        RingProducer::frame(v, env);
        // core 1 keeps up (two entries per frame), except for stallFrames in every 40000
        consume(frames++ % 40000 < stallFrames ? 0 : 2);
    }
    void config(int, uint8_t) {}
};

int lossyCheck(int argc, char** argv, rc_matrix_t waves, rc_matrix_t pulldowns)
{
    int bad = 0;
    for (uint32_t stall : { 3000u, 30000u })
    for (int i = 0; i < argc; i++)
    {
        stallFrames = stall;
        std::vector<picosid::Write> w;
        if (!picosid::readDump(argv[i], w))
            continue;
        const auto* params = reinterpret_cast<const pf6581_params*>(pfParamsWords);
        // the reference: every entry consumed at once
        static FilterSink ref;
        ref.params = params;
        ref.out.clear();
        pf6581_init_fpu(&ref.f, params);
        pf6581_set_env_dac_fpu(&ref.f, pfEnvDAC);
        ref.sum = true;
        static picosid::VoicePipe<FilterSink, false> p1;
        p1.init(&ref, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], params->rateDiv);
        p1.reset();
        picosid::feedDumpPacked(p1, w.data(), w.size());
        // the lossy ring
        static SimShared sh;
        sh.head = sh.tail = 0;
        static LossySink ls;
        ls = LossySink();
        ls.sh = &sh;
        ls.lossy = true;
        ls.params = params;
        pf6581_init_fpu(&ls.f, params);
        pf6581_set_env_dac_fpu(&ls.f, pfEnvDAC);
        static picosid::VoicePipe<LossySink, false> p2;
        p2.init(&ls, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], params->rateDiv);
        p2.reset();
        picosid::feedDumpPacked(p2, w.data(), w.size());
        ls.publish();                   // the last frames (published in groups)
        ls.consume(UINT32_MAX);
        ls.resync();                    // as the next frame would (the run ended dirty)
        ls.consume(UINT32_MAX);
        const pf6581& a = ref.f;
        const pf6581& b = ls.f;
        const bool same = a.fc == b.fc && a.res == b.res && a.vol == b.vol && a.filt1 == b.filt1 &&
                          a.filt2 == b.filt2 && a.filt3 == b.filt3 && a.filtE == b.filtE && a.lp == b.lp &&
                          a.bp_ == b.bp_ && a.hp_ == b.hp_ && a.voice3off == b.voice3off &&
                          a.vwTerm == b.vwTerm && a.summer == b.summer && a.mixer == b.mixer;
        std::printf("stall %5lu  %-34s frames %llu, dropped %lu (%.1f%%), resyncs %llu, caught up %llu times, "
                    "register mismatches %llu, final filter registers %s\n",
                    (unsigned long)stall, argv[i], (unsigned long long)ls.frames, (unsigned long)ls.dropped,
                    100. * ls.dropped / double(ls.frames), (unsigned long long)ls.resyncs,
                    (unsigned long long)ls.catchUps, (unsigned long long)ls.mismatches,
                    same ? "SAME" : "DIFFER");
        if (!same)
            std::printf("  ref: fc %u res %td vol %td filt %d%d%d%d modes %d%d%d off %d | lossy: fc %u res %td "
                        "vol %td filt %d%d%d%d modes %d%d%d off %d; shadow %02x %02x %02x %02x\n",
                        a.fc, a.res - params->resonance[0], a.vol - params->volume[0], a.filt1, a.filt2,
                        a.filt3, a.filtE, a.lp, a.bp_, a.hp_, a.voice3off, b.fc, b.res - params->resonance[0],
                        b.vol - params->volume[0], b.filt1, b.filt2, b.filt3, b.filtE, b.lp, b.bp_, b.hp_,
                        b.voice3off, ls.shadow[0], ls.shadow[1], ls.shadow[2], ls.shadow[3]);
        bad += !same || ls.mismatches != 0 || ls.consumed + ls.dropped != ls.frames;
    }
    return bad;
}

// --render <dump> <out.wav>: the integer pipe on packed words, as the board runs it; the
// filter's step outputs as a mono WAV at the step rate (for comparing with the board)
int render(const char* dump, const char* out, rc_matrix_t waves, rc_matrix_t pulldowns)
{
    std::vector<picosid::Write> w;
    if (!picosid::readDump(dump, w))
        return 1;
    static FilterSink sink;
    sink.params = reinterpret_cast<const pf6581_params*>(pfParamsWords);
    pf6581_init_fpu(&sink.f, sink.params);
    pf6581_set_env_dac_fpu(&sink.f, pfEnvDAC);
    sink.sum = true;
    static picosid::VoicePipe<FilterSink, false> pipe;
    pipe.init(&sink, pfOscDAC, pfEnvDAC, (*waves)[0], (*pulldowns)[0], sink.params->rateDiv);
    pipe.reset();
    // the fast share of pv_clock3's voice parts, per 0.25 s
    uint64_t lastC = 0, lastF = 0, lastB = 0;
    picosid::packDump(w.data(), w.size(), [&](uint32_t x) {
        pipe.packed(x);
        const uint64_t c = pipe.cycles3 + pipe.cycles1;
        if (c - lastC >= 246312)
        {
            const uint64_t calls = (pipe.cycles3 - lastB) / 3;
            std::printf("%7.2f s: fast %5.1f%%, batched %5.1f%%\n", c / 985248.0,
                        calls ? 100.0 * (pipe.fastParts - lastF) / (6.0 * calls) : 0.0,
                        100.0 * (pipe.cycles3 - lastB) / double(c - lastC));
            lastC = c; lastF = pipe.fastParts; lastB = pipe.cycles3;
        }
    });
    const uint32_t rate = 985248 / sink.params->rateDiv;
    FILE* f = std::fopen(out, "wb");
    if (!f)
        return 1;
    const uint32_t n = static_cast<uint32_t>(sink.out.size()), bytes = n * 2;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (uint16_t v : sink.out)
        u16(static_cast<uint16_t>(v ^ 0x8000));     // unsigned to signed
    std::fclose(f);
    std::printf("%u steps at %u Hz to %s\n", n, rate, out);
    return 0;
}

// --8580 <pfbuild -8 dir>: every 8580 profile's block through the integer pipe with 8580
// voices (as the board's self-test runs it on the active 8580 profile): the steps and their
// hash per profile, into pipe8580_expected.h
struct FilterSink8580
{
    pf8580 f;
    const pf8580_params* params;
    const float* env;
    uint32_t hash = 2166136261u;
    size_t steps = 0;
    void frame(const int32_t v[3], const uint8_t e[3])
    {
        uint32_t x = pf8580_clock_sum(&f, v, e);
        steps++;
        for (int i = 0; i < 4; i++)
        {
            hash = (hash ^ (x & 0xff)) * 16777619u;
            x >>= 8;
        }
    }
    void write(int reg, uint8_t value) { pf8580_write(&f, reg, value); }
    void config(int, uint8_t) {}
    void reset() { pf8580_init(&f, params); }
};

int expected8580(const char* dir)
{
    const std::string d = dir;
    FILE* names = std::fopen((d + "/names.txt").c_str(), "r");
    if (!names)
    {
        std::perror("names.txt");
        return 1;
    }
    auto waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
    auto pulldowns = reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::CSG8580, reSIDfp::AVERAGE);
    std::unique_ptr<pf8580_params> p(new pf8580_params());
    static float osc[4096], env[256];
    FILE* out = std::fopen("pipe8580_expected.h", "w");
    std::fprintf(out, "// generated by pipecheck --8580: the integer pipe's filter steps, per 8580 profile\n"
                      "static const struct { const char* name; uint32_t steps, hash; } pipe8580Expected[] = {\n");
    char line[256];
    for (int i = 0; std::fgets(line, sizeof line, names); i++)
    {
        line[std::strcspn(line, "\r\n")] = 0;
        FILE* b = std::fopen((d + "/" + std::to_string(i) + ".bin").c_str(), "rb");
        if (!b || std::fread(p.get(), sizeof(pf8580_params), 1, b) != 1
            || std::fread(osc, sizeof osc, 1, b) != 1 || std::fread(env, sizeof env, 1, b) != 1)
        {
            std::fprintf(stderr, "can't read profile %d\n", i);
            return 1;
        }
        std::fclose(b);
        static FilterSink8580 sink;
        sink = FilterSink8580();
        sink.params = p.get();
        pf8580_init(&sink.f, p.get());
        pf8580_set_env_dac(&sink.f, env);
        static picosid::VoicePipe<FilterSink8580, false> pipe;
        pipe.init(&sink, osc, env, (*waves)[0], (*pulldowns)[0], p->rateDiv, false);
        pipe.reset();
        picosid::feedDumpPacked(pipe, picosid::benchDump, picosid::benchDumpCount);
        std::printf("%-36s %zu steps, hash %08lx (%.1f%% by pv_clock3)\n", line, sink.steps,
                    (unsigned long)sink.hash, 100. * pipe.cycles3 / double(pipe.cycles3 + pipe.cycles1));
        std::fprintf(out, "    { \"%s\", %zuu, 0x%08lxu },\n", line, sink.steps, (unsigned long)sink.hash);
    }
    std::fprintf(out, "};\n");
    std::fclose(out);
    std::fclose(names);
    return 0;
}

int main(int argc, char** argv)
{
    if (argc > 2 && std::strcmp(argv[1], "--8580") == 0)
        return expected8580(argv[2]);
    // --render <dump> <out.wav> [weak|average|strong]: the combined waveforms' strength, as
    // the profile has it on the board (the self-test's: average)
    if (argc > 3 && std::strcmp(argv[1], "--render") == 0)
    {
        reSIDfp::CombinedWaveforms cw = reSIDfp::AVERAGE;
        if (argc > 4)
            cw = std::strcmp(argv[4], "weak") == 0 ? reSIDfp::WEAK
               : std::strcmp(argv[4], "strong") == 0 ? reSIDfp::STRONG : reSIDfp::AVERAGE;
        return render(argv[2], argv[3], reSIDfp::WaveformCalculator::getInstance()->getWaveTable(),
                      reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581, cw));
    }
    if (argc > 2 && std::strcmp(argv[1], "--lossy") == 0)
        return lossyCheck(argc - 2, argv + 2, reSIDfp::WaveformCalculator::getInstance()->getWaveTable(),
                          reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581, reSIDfp::AVERAGE)) ? 1 : 0;
    if (argc > 1)
    {
        return loads(argc - 1, argv + 1, reSIDfp::WaveformCalculator::getInstance()->getWaveTable(),
                     reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581, reSIDfp::AVERAGE)) != 0;
    }
    auto waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
    auto pulldowns = reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581, reSIDfp::AVERAGE);
    static FilterSink ref, sum, pk;
    run<true>(ref, waves, pulldowns);
    run<false>(sum, waves, pulldowns);
    run<false>(pk, waves, pulldowns, true);
    std::printf("packed words: %zu steps, hash %08lx: %s\n", pk.out.size(), (unsigned long)pk.hash,
                pk.hash == sum.hash && pk.out.size() == sum.out.size() ? "SAME as per-cycle words"
                                                                       : "DIFFER from per-cycle words");
    {
        // the packed words, for checking the PIO program (firmware/host/piosim.py)
        FILE* pw = std::fopen("packed_words.bin", "wb");
        size_t count = 0;
        picosid::packDump(picosid::benchDump, picosid::benchDumpCount, [&](uint32_t x) {
            std::fwrite(&x, 4, 1, pw);
            count++;
        });
        std::fclose(pw);
        std::printf("%zu packed words (%.1f per 1000 SID cycles)\n", count,
                    1000. * count / double(FB_SID_CYCLES));
    }
    const bool ok = ref.out.size() == FB_STEPS && ref.hash == FB_STEP_HASH;
    std::printf("float pipe: %zu steps (bench %llu), step hash %08lx (bench %08lx): %s\n",
                ref.out.size(), (unsigned long long)FB_STEPS, (unsigned long)ref.hash,
                (unsigned long)FB_STEP_HASH, ok ? "MATCH" : "DIFFER");
    // the integer hand-off vs the float one
    size_t n = std::min(ref.out.size(), sum.out.size()), differ = 0;
    int maxd = 0;
    double se = 0., sr = 0., mean = 0.;
    for (size_t i = 0; i < n; i++)
        mean += ref.out[i];
    mean /= n ? n : 1;
    for (size_t i = 0; i < n; i++)
    {
        const int d = int(sum.out[i]) - int(ref.out[i]);
        differ += d != 0;
        maxd = std::max(maxd, std::abs(d));
        se += double(d) * d;
        sr += (ref.out[i] - mean) * (ref.out[i] - mean);
    }
    std::printf("integer pipe: %zu steps, hash %08lx; vs float: %zu differ (%.2f%%), max %d, "
                "error %.1f dB below the signal\n", sum.out.size(), (unsigned long)sum.hash,
                differ, 100. * differ / (n ? n : 1), maxd, se > 0 ? 10. * std::log10(sr / se) : 999.);
    // both as raw 16-bit at the step rate, for screening (pipe_float.raw, pipe_int.raw)
    for (int k = 0; k < 2; k++)
    {
        FILE* r = std::fopen(k ? "pipe_int.raw" : "pipe_float.raw", "wb");
        const std::vector<uint16_t>& o = k ? sum.out : ref.out;
        for (uint16_t x : o)
        {
            const int16_t y = static_cast<int16_t>(int(x) - 32768);
            std::fwrite(&y, 2, 1, r);
        }
        std::fclose(r);
    }
    FILE* f = std::fopen("pipe_expected.h", "w");
    if (f)
    {
        std::fprintf(f, "// generated by pipecheck: the integer pipe's filter steps\n"
                        "#define PIPE_STEPS %zuull\n#define PIPE_STEP_HASH 0x%08lxu\n",
                     sum.out.size(), (unsigned long)sum.hash);
        std::fclose(f);
    }
    return ok && pk.hash == sum.hash ? 0 : 1;
}
