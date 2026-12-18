/*
 * picosid-grue filter bench (docs/next-steps.md B4): the fixed-point 6581 filter on the
 * RP2354 at 276 MHz.
 *
 * The SID core's voices play a register dump (gen/benchdump.cpp) and are buffered a block
 * at a time; then the filter runs over the block, timed with the Cortex-M33 cycle counter.
 * Twice: with the bit-by-bit integer square root, and with the FPU one. The hashes are
 * checked against the host's (gen/expected.h, from firmware/host/pfexport), so the board
 * must compute exactly what the PC does.
 *
 * Output on the USB serial port; press any key to run again.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <cstdio>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "hardware/sync.h"

#include "sidcore.h"
#include "pvcore.h"
#include "filterbench.h"
#include "pfilter6581_fpu.h"

#include "gen/expected.h"
#include "calib.h"

CAL_FN(calAluRam, ".time_critical.cal1", CAL_ALU)
CAL_FN(calLdRam, ".time_critical.cal2", CAL_LD)
CAL_FN(calStRam, ".time_critical.cal3", CAL_ST)
CAL_FN(calBrRam, ".time_critical.cal4", CAL_BR)
CAL_FN(calAluX, ".scratch_x.cal1", CAL_ALU)
CAL_FN(calLdX, ".scratch_x.cal2", CAL_LD)
CAL_FN(calAluFlash, ".flashdata.cal1", CAL_ALU)
CAL_FN(calLdFlash, ".flashdata.cal2", CAL_LD)

extern "C" const uint32_t pfParamsWords[];
extern "C" const char pfParamsProfile[];
extern "C" const float pfOscDAC[4096];
extern "C" const float pfEnvDAC[256];

namespace picosid
{
extern const size_t benchDumpCount;
extern const Write benchDump[];
}

namespace
{

volatile uint32_t& DEMCR = *reinterpret_cast<volatile uint32_t*>(0xE000EDFC);
volatile uint32_t& DWT_CTRL = *reinterpret_cast<volatile uint32_t*>(0xE0001000);
volatile uint32_t& DWT_CYCCNT = *reinterpret_cast<volatile uint32_t*>(0xE0001004);

void cyclesInit()
{
    DEMCR |= 1u << 24;      // TRCENA
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;         // CYCCNTENA
}

uint32_t now() { return DWT_CYCCNT; }

// the breakdown runs (FPU sqrt): spreads off, or the heaviest routing forced
int mode = 0;   // 0 normal, 1 summer spread off, 2 mixer spread off, 3 both off, 4 heavy routing

void writeForced(pf6581* f, int reg, uint8_t value)
{
    if (mode == 4 && (reg == 0x17 || reg == 0x18))
        return;     // all voices and EXT IN into the filter, LP+BP+HP, resonance 15
    pf6581_write_fpu(f, reg, value);
}

template <class Voices>
void runWith(const char* label, bool fpu, Voices* sid);

// The voices alone over the dump: pv_clock only, then with the Q15 conversion; and the
// same loop with no voice work (the writes and the loop)
void voiceParts()
{
    auto* pv = new picosid::PvCore(pfOscDAC, pfEnvDAC);
    for (int mode = 0; mode < 4; mode++)
    {
        pv_init(&pv->pv, 1, pv->pv.waveTables, pv->pv.pulldownTables);
        const picosid::Write* w = picosid::benchDump;
        const size_t n = picosid::benchDumpCount;
        uint64_t cycles = 0;
        uint32_t sink = 0;
        const uint32_t t0 = now();
        for (size_t i = 0; i < n; i++)
        {
            uint32_t c = w[i].delta;
            if (mode == 3)
            {
                for (; c >= 3; c -= 3)
                {
                    uint16_t wv[3][3];
                    uint8_t e[3][3];
                    pv_clock3(&pv->pv, wv, e);
                    sink += wv[0][0] + e[2][0];
                }
            }
            for (; c > 0; c--)
            {
                if (mode == 0)
                {
                    uint16_t wv[3];
                    uint8_t e[3];
                    pv_clock(&pv->pv, wv, e);
                    sink += wv[0] + e[0];
                }
                else if (mode == 1)
                {
                    int32_t v[3];
                    uint8_t e[3];
                    pv->clockVoices(v, e);
                    sink += (uint32_t)v[0];
                }
                else if (mode == 2)
                    sink += c;
                else
                {
                    uint16_t wv[3];
                    uint8_t e[3];
                    pv_clock(&pv->pv, wv, e);
                    sink += wv[0] + e[0];
                }
            }
            cycles += w[i].delta;
            pv->write(w[i].reg, w[i].value);
        }
        const uint32_t spent = now() - t0;
        static const char* names[] = { "pv_clock alone      ", "with the Q15 output ",
                                       "the loop, no voices ", "pv_clock3 (batches) " };
        printf("  %s: %.1f CPU cycles per SID cycle (%lu)\n", names[mode],
               double(spent) / double(cycles), (unsigned long)sink);
    }
    // fixed waveforms on all three voices (gate on, ADSR 0x09/0xa9)
    static const struct { uint8_t ctrl; const char* name; } fixed[] = {
        {0x21, "saw x3             "}, {0x41, "pulse x3           "}, {0x11, "triangle x3        "},
        {0x81, "noise x3           "}, {0x61, "pulse+saw x3       "}, {0x00, "off (waveform 0) x3"},
    };
    for (auto& t : fixed)
    {
        pv_init(&pv->pv, 1, pv->pv.waveTables, pv->pv.pulldownTables);
        for (int i = 0; i < 3; i++)
        {
            pv->write(i * 7 + 0, 0x35);
            pv->write(i * 7 + 1, (uint8_t)(0x10 + 7 * i));
            pv->write(i * 7 + 3, 0x08);
            pv->write(i * 7 + 5, 0x09);
            pv->write(i * 7 + 6, 0xa9);
            pv->write(i * 7 + 4, t.ctrl);
        }
        uint32_t sink = 0;
        const uint32_t n = 200000;
        const uint32_t t0 = now();
        for (uint32_t i = 0; i < n; i++)
        {
            uint16_t wv[3];
            uint8_t e[3];
            pv_clock(&pv->pv, wv, e);
            sink += wv[0];
        }
        printf("  %s: %.1f CPU cycles per SID cycle (%lu);", t.name,
               double(now() - t0) / n, (unsigned long)sink);
        {
            uint32_t fastParts = 0;
            const uint32_t t1 = now();
            for (uint32_t i = 0; i < n / 3; i++)
            {
                uint16_t wv[3][3];
                uint8_t e[3][3];
                fastParts += (uint32_t)pv_clock3(&pv->pv, wv, e);
                sink += wv[0][0];
            }
            printf(" batched %.1f (%.0f%% fast);", double(now() - t1) / (3 * (n / 3)),
                   100.0 * fastParts / (6.0 * (n / 3)));
            {
                const uint32_t irq = save_and_disable_interrupts();
                uint32_t mn = 0xffffffff, total = 0;
                for (int i = 0; i < 3000; i++)
                {
                    uint16_t wv[3][3];
                    uint8_t e[3][3];
                    const uint32_t a0 = now();
                    pv_clock3(&pv->pv, wv, e);
                    const uint32_t d = now() - a0;
                    total += d;
                    if (d < mn) mn = d;
                    sink += wv[0][0];
                }
                restore_interrupts(irq);
                printf(" one call: min %lu, avg %.0f;", (unsigned long)mn, total / 3000.0);
            }
        }
        for (int parts = 1; parts <= 4; parts <<= 1)
        {
            const uint32_t t1 = now();
            for (uint32_t i = 0; i < n; i++)
            {
                uint16_t wv[3];
                uint8_t e[3];
                pv_clock_parts(&pv->pv, wv, e, parts);
                sink += wv[0];
            }
            printf(" %s %.1f", parts == 1 ? "wave clock" : parts == 2 ? "env clock" : "output",
                   double(now() - t1) / n);
        }
        printf("\n");
    }
    delete pv;
}

void run(const char* label, bool fpu, bool flatVoices = false)
{
    if (flatVoices)
    {
        auto* pv = new picosid::PvCore(pfOscDAC, pfEnvDAC);
        runWith(label, fpu, pv);
        delete pv;
        return;
    }
    auto* sid = new picosid::SidCore();     // a fresh core: the same start as the host's
    sid->setChipModel(reSIDfp::MOS6581);
    sid->setVoiceDACs(pfOscDAC, pfEnvDAC);   // the profile's voice DACs
    sid->reset();
    runWith(label, fpu, sid);
    delete sid;
}

template <class Voices>
void runWith(const char* label, bool fpu, Voices* sid)
{
    const auto* p = reinterpret_cast<const pf6581_params*>(pfParamsWords);
    pf6581 f;
    picosid::FilterBenchResult r;
    if (fpu)
    {
        pf6581_init_fpu(&f, p);
        if (mode == 4)
        {
            pf6581_write_fpu(&f, 0x17, 0xff);
            pf6581_write_fpu(&f, 0x18, 0x7f);
        }
        r = picosid::runFilterBench(*sid, f, picosid::benchDump, picosid::benchDumpCount,
                                    pf6581_clock_avg_fpu, writeForced, now);
    }
    else
    {
        pf6581_init(&f, p);
        r = picosid::runFilterBench(*sid, f, picosid::benchDump, picosid::benchDumpCount,
                                    pf6581_clock_avg, pf6581_write, now);
    }

    const double budget = clock_get_hz(clk_sys) / picosid::PAL_CLOCK;
    const double avg = double(r.cpuCycles) / double(r.sidCycles);
    const double worst = double(r.worstBlock) / picosid::FB_BLOCK;
    const double step = double(r.stepCycles) / double(r.steps);
    const double stepBudget = budget * FB_RATE_DIV;
    if (mode != 0)
    {
        printf("%s: %.1f CPU cycles per step (budget %.0f, %.0f%%); %.1f per SID cycle with the"
               " bench loop\n", label, step, stepBudget, 100.0 * step / stepBudget, avg);
        return;
    }
    printf("%s: %.1f CPU cycles per filter step; budget %.0f (core 1), so %.0f%%\n",
           label, step, stepBudget, 100.0 * step / stepBudget);
    printf("%s: voices %.1f CPU cycles per SID cycle; budget %.0f (core 0), so %.0f%%\n",
           label, double(r.voiceCycles) / double(r.sidCycles), budget,
           100.0 * double(r.voiceCycles) / double(r.sidCycles) / budget);
    const bool inOk = r.inputHash == FB_INPUT_HASH;
    const bool outOk = r.outputHash == FB_OUTPUT_HASH;
    printf("%s: %.1f CPU cycles per SID cycle, worst %d-cycle block %.1f; budget %.0f, so %.0f%%"
           " (worst); inputs %s, outputs %s\n",
           label, avg, picosid::FB_BLOCK, worst, budget, 100.0 * worst / budget,
           inOk ? "match" : "DIFFER", outOk ? "match the host" : (inOk ? "DIFFER" : "not comparable"));
    if (!inOk || !outOk)
        printf("  hashes: inputs %08lx (host %08lx), outputs %08lx (host %08lx)\n",
               (unsigned long)r.inputHash, (unsigned long)FB_INPUT_HASH,
               (unsigned long)r.outputHash, (unsigned long)FB_OUTPUT_HASH);
}

} // namespace

int main()
{
    stdio_init_all();
    cyclesInit();

    vreg_set_voltage(VREG_VOLTAGE_1_30);
    sleep_ms(10);
    set_sys_clock_khz(276000, true);
    sleep_ms(10);

    while (true)
    {
        while (!stdio_usb_connected())
            sleep_ms(100);
        sleep_ms(500);
        printf("\npicosid-grue filter bench: the fixed-point 6581 filter, clk_sys %lu MHz\n"
               "profile \"%s\", %lu SID cycles of a register dump; the filter every %d cycle(s)\n",
               (unsigned long)(clock_get_hz(clk_sys) / 1000000), pfParamsProfile,
               (unsigned long)FB_SID_CYCLES, (int)FB_RATE_DIV);
        run("integer sqrt", false);
        run("FPU sqrt    ", true);
        run("flat voices ", true, true);
        {
            static uint32_t mem[8];
            static uint32_t memX[8] __attribute__((section(".scratch_y.calmem")));
            struct { uint32_t (*fn)(uint32_t, uint32_t*); uint32_t* m; const char* name; double ops; } cal[] = {
                {calAluRam, mem, "16 ALU, code in SRAM       ", 16}, {calLdRam, mem, "16 loads, code in SRAM     ", 16},
                {calStRam, mem, "16 stores, code in SRAM    ", 16}, {calBrRam, mem, "8 taken branches, SRAM     ", 8},
                {calAluX, mem, "16 ALU, code in scratch X  ", 16}, {calLdX, memX, "16 loads, scratch X/Y      ", 16},
                {calLdX, mem, "16 loads, scratch X, SRAM  ", 16},
                {calAluFlash, mem, "16 ALU, code in flash      ", 16}, {calLdFlash, mem, "16 loads, code in flash    ", 16},
            };
            printf("calibration (CPU cycles per instruction, the loop's subs/bne included):\n");
            for (auto& c : cal)
            {
                const uint32_t n = 100000;
                const uint32_t t0 = now();
                c.fn(n, c.m);
                printf("  %s: %.2f\n", c.name, double(now() - t0) / n / (c.ops + 2));
            }
        }
        printf("voices alone (flat C):\n");
        voiceParts();

        // the breakdown (the parameter block is in RAM: changed here, put back after)
        auto* pw = const_cast<pf6581_params*>(reinterpret_cast<const pf6581_params*>(pfParamsWords));
        const int32_t ss = pw->summerSpread, ms = pw->mixerSpread;
        printf("breakdown, FPU sqrt (outputs not checked):\n");
        mode = 1; pw->summerSpread = 0; run("  summer spread off ", true); pw->summerSpread = ss;
        mode = 2; pw->mixerSpread = 0; run("  mixer spread off  ", true); pw->mixerSpread = ms;
        mode = 3; pw->summerSpread = 0; pw->mixerSpread = 0; run("  both spreads off  ", true);
        pw->summerSpread = ss; pw->mixerSpread = ms;
        mode = 4; run("  heavy routing     ", true);
        mode = 0;
        printf("done; press any key to run again\n");
        while (getchar_timeout_us(100000) < 0)
            ;
    }
}
