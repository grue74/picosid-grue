/*
 * picosid-grue bench: how many CPU cycles the SID core takes per SID cycle on the RP2354.
 *
 * Runs the built-in test script (firmware/core/testscript.h) through the core for both chip
 * models, timed with the Cortex-M33 cycle counter, first at the stock 150 MHz and then at
 * 276 MHz. The checksums must match between the runs (and roughly the host's).
 * Output on the USB serial port; press any key to run again.
 *
 * The board doesn't need to be in a C64: USB power is enough.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#include <cstdio>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"

#include "sidcore.h"
#include "testscript.h"

namespace
{

// The Cortex-M33 cycle counter (DWT), set up by hand to avoid needing CMSIS.
volatile uint32_t& DEMCR = *reinterpret_cast<volatile uint32_t*>(0xE000EDFC);
volatile uint32_t& DWT_CTRL = *reinterpret_cast<volatile uint32_t*>(0xE0001000);
volatile uint32_t& DWT_CYCCNT = *reinterpret_cast<volatile uint32_t*>(0xE0001004);

void cyclesInit()
{
    DEMCR |= 1u << 24;      // TRCENA
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;         // CYCCNTENA
}

constexpr uint32_t WINDOW = 1000;   // SID cycles per timing window

struct Result
{
    uint64_t sidCycles = 0;
    uint64_t cpuCycles = 0;
    uint32_t worstWindow = 0;       // CPU cycles of the slowest WINDOW SID cycles
    double checksum = 0.;
};

picosid::SidCore* sid;

Result runScript(const std::vector<picosid::Write>& writes)
{
    Result r;
    uint32_t windowStart = DWT_CYCCNT, inWindow = 0;
    float acc = 0.f;

    auto run = [&](uint32_t cycles) {
        for (uint32_t i = 0; i < cycles; i++)
        {
            acc += sid->clock();
            if (++inWindow == WINDOW)
            {
                const uint32_t now = DWT_CYCCNT;
                const uint32_t spent = now - windowStart;
                r.cpuCycles += spent;
                if (spent > r.worstWindow)
                    r.worstWindow = spent;
                r.sidCycles += WINDOW;
                r.checksum += acc;
                acc = 0.f;
                inWindow = 0;
                windowStart = DWT_CYCCNT;   // the bookkeeping above isn't counted
            }
        }
    };

    for (const picosid::Write& w : writes)
    {
        run(w.delta);
        sid->write(w.reg, w.value);
    }
    run(static_cast<uint32_t>(picosid::PAL_CLOCK / 2));
    return r;
}

void bench(const char* label)
{
    const uint32_t mhz = clock_get_hz(clk_sys) / 1000000;
    printf("\n== %s: clk_sys %lu MHz\n", label, static_cast<unsigned long>(mhz));

    static const picosid::TestScript script;
    for (int m = 0; m < 2; m++)
    {
        const bool is6581 = m == 0;
        const uint32_t t0 = DWT_CYCCNT;
        sid->setChipModel(is6581 ? reSIDfp::MOS6581 : reSIDfp::CSG8580);
        sid->reset();
        const uint32_t setup = DWT_CYCCNT - t0;

        const Result r = runScript(script.writes);
        const double perCycle = double(r.cpuCycles) / double(r.sidCycles);
        const double worst = double(r.worstWindow) / WINDOW;
        // the budget: CPU cycles per PAL SID cycle at this clock
        const double budget = clock_get_hz(clk_sys) / picosid::PAL_CLOCK;
        printf("%s: setup %.1f ms; %.1f CPU cycles per SID cycle (worst %lu-cycle window %.1f);"
               " budget %.0f, so %.0f%% used; checksum %.6f\n",
               is6581 ? "6581" : "8580", setup / (mhz * 1000.0), perCycle,
               static_cast<unsigned long>(WINDOW), worst, budget, 100.0 * worst / budget,
               r.checksum);
    }
}

// Time each part of the per-cycle work alone, with all three voices busy.
void profileParts()
{
    sid->setChipModel(reSIDfp::MOS6581);
    sid->reset();
    const uint8_t setup[][2] = {
        {0x00, 0x00}, {0x01, 0x1c}, {0x02, 0x00}, {0x03, 0x08}, {0x05, 0x09}, {0x06, 0xa9}, {0x04, 0x41},
        {0x07, 0x00}, {0x08, 0x25}, {0x0c, 0x09}, {0x0d, 0xa9}, {0x0b, 0x21},
        {0x0e, 0x00}, {0x0f, 0x31}, {0x13, 0x09}, {0x14, 0xa9}, {0x12, 0x81}, {0x18, 0x0f},
    };
    for (auto& w : setup)
        sid->write(w[0], w[1]);

    static const struct { int parts; const char* name; } tests[] = {
        {1, "waveform clock"}, {2, "envelope clock"}, {4, "voice output"}, {7, "all three"},
    };
    printf("\nparts, 3 voices busy (saw, pulse, noise), CPU cycles per SID cycle:\n");
    for (auto& t : tests)
    {
        volatile float sink = 0.f;
        const uint32_t n = 200000;
        const uint32_t t0 = DWT_CYCCNT;
        float acc = 0.f;
        for (uint32_t i = 0; i < n; i++)
            acc += sid->clockParts(t.parts);
        const uint32_t spent = DWT_CYCCNT - t0;
        sink = acc;
        (void)sink;
        printf("  %-16s %6.1f\n", t.name, double(spent) / n);
    }
    {
        const uint32_t n = 200000;
        const uint32_t t0 = DWT_CYCCNT;
        float acc = 0.f;
        for (uint32_t i = 0; i < n; i++)
            acc += sid->clock();
        printf("  %-16s %6.1f  (the real clock(): with sync and mixing; %f)\n", "clock()",
               double(DWT_CYCCNT - t0) / n, double(acc));
    }
}

} // namespace

int main()
{
    stdio_init_all();
    cyclesInit();

    while (!stdio_usb_connected())
        sleep_ms(100);
    sleep_ms(500);
    printf("\npicosid-grue bench: the SID core (voices, no filter) on the RP2354\n");

    sid = new picosid::SidCore();

    while (true)
    {
        set_sys_clock_khz(150000, true);
        sleep_ms(10);
        bench("stock");
        profileParts();

        // 276 MHz; the core voltage up to 1.30 V first
        vreg_set_voltage(VREG_VOLTAGE_1_30);
        sleep_ms(10);
        set_sys_clock_khz(276000, true);
        sleep_ms(10);
        bench("overclocked");

        set_sys_clock_khz(150000, true);
        vreg_set_voltage(VREG_VOLTAGE_DEFAULT);
        printf("\npress any key to run again\n");
        while (getchar_timeout_us(100000) < 0)
            ;
    }
}
