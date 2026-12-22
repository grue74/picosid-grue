// picosid: alternative firmware for the PD-SID (RP2350 at 300 MHz). It sounds like a SID:
// the voices are residfp-grue's, cycle-exact (core/pvoice.c), the filter is residfp-grue's
// 6581 or 8580 model in fixed point, with the distortion and per-chip profiles
// (core/pfilter6581.c, pfilter8580.c). PWM audio on GPIO 26.
//
// HOW THE WORK IS SPLIT, AND WHY
//
// A SID cycle is ~1 us, and at 300 MHz that is ~304 CPU cycles per core. The voices alone
// need most of one core and the filter most of the other, so:
//
// - Core 0, interrupts off: the bus and the voices.
//   - PIO0 samples the bus once per Φ2 cycle (core/buspio.h) but pushes one word per SID
//     access or per 32 idle cycles, with the idle count packed in: core 0 reads ~32 words
//     per 1000 cycles instead of 1000. A DMA copies the words into a 1024-word ring
//     (busRing), so a player's burst of writes never overflows the PIO's 8-word FIFO while
//     core 0 is busy.
//   - core/sidpipe.h applies each write at its cycle and clocks the voices 3 cycles at a
//     time (pv_clock3), single cycles only up to a write. Every rateDiv cycles it hands
//     core 1 a frame: the voices' waveform sums, integers only (core 1 applies the
//     envelopes once per frame), and the filter's register writes in order.
//   - The frame ring (core/framering.h) never makes core 0 wait: if core 1 falls behind,
//     frames are dropped (a gap in the sound) rather than C64 writes.
//   - If core 0 itself falls behind the bus (OVERLOAD_ON words), the voices' overload rule
//     makes the envelopes cheaper until it has caught up (core/pvoice.c, at its top).
//   - It keeps the register file the reads are served from current (core/sidregs.h), and
//     takes the configuration protocol and the firmware update on $D41D-$D41F
//     (core/sidconfig.h, core/fwupdate.h).
// - Reads cost no CPU: PIO1 and three chained DMA channels answer them from a 32-byte table
//   (core/readpio.h). Core 0 runs up to ~30 us behind the bus, too late for a SID-model
//   check that reads OSC3 a few cycles after a write, so core 1's interrupt serves those
//   reads ahead of core 0 (core/fake3.h, fakeRun).
// - Core 1: the filter, the audio and everything slow.
//   - The filter runs once per frame (every rateDiv SID cycles, 4 in the release build) on
//     the frame's averaged voices, which cancels most of what the lower rate would alias.
//     Its per-step code is in scratch X, core 1's own RAM bank (CMakeLists.txt); the
//     6581's square roots use the FPU (pfilter6581_fpu).
//   - The output levels go into the audio ring; a DMA paced by the PWM's wrap takes one per
//     PWM period, so the sound is evenly timed however core 1's work bunches up. The ring
//     is held ~2 ms full (AUDIO_TARGET): the latency against a real SID. The PWM period
//     follows the C64's clock, measured each second.
//   - USB (the console and its status lines), the paddles (a PIO per POT line), the saved
//     settings (core/settingslog.h), profile switches (the filter's tables are built on the
//     board from a profile's ~35 numbers: ~1.2 s, muted) and the watchdog.
// - Memory: the firmware runs from RAM (copy_to_ram), so the per-cycle code never waits on
//   the flash (a cache miss, or a settings save's erase, which stops all flash reads while
//   it lasts). Only code that runs with the sound off stays in flash: the profile builder
//   (residfp's model) and the update's worker (ld/section_copy_to_ram_rodata.incl). Flash
//   erases and programs pause the audio DMA (FlashGuard: they stall the DMA's writes, and
//   with them the read answers). The two DMA rings sit at the top of RAM above the heap
//   (their alignment would otherwise pad .bss by up to 8 KB).
// - Updates go into the other of two flash slots and boot on trial: the C64 must confirm
//   the new firmware within TRIAL_US, else the board goes back to the old one.
//
// Builds: the release ("lean", PICOSID_LEAN) leaves out the self-test and its data. The
// full build adds the self-test (key t, without a C64): core 0 takes its bus words from a
// recorded dump as fast as it can, the filter's outputs must hash to the PC's (host/
// pipecheck, gen/pipe_expected.h), and the speed shows the margin over a real C64.
//
// The history and the measurements behind each choice: docs/next-steps.md.
//
// Copyright (C) 2026 Jarkko Lehti. GPL v2 or later.

#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <cstdarg>
extern "C" char __end__;      // the heap's start (the linker script)
extern "C" char __HeapLimit;  // its end: the DMA rings above it (CMakeLists.txt)
#include <cstring>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "hardware/sync.h"
#include "hardware/vreg.h"
#include "tusb.h"
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/qmi.h"
#include "boot/bootrom_constants.h"
#include "boot/picobin.h"
#include "boot/picoboot_constants.h"

#include "WaveformCalculator.h"
#include "testscript.h"
#include "sidpipe.h"
#include "buspio.h"
#include "readpio.h"
#include "fake3.h"
#include "sidregs.h"
#include "sidconfig.h"
#include "settingslog.h"
#include "fwupdate.h"
#include "hardware/flash.h"
#include "hardware/adc.h"
#include "hardware/regs/addressmap.h"
#include "pfilter6581_fpu.h"
#include "gen/pipe_expected.h"
#include "gen/pipe8580_expected.h"   // pipecheck --8580 (pfbuild -8 blocks)
#include "framering.h"
#include "pfprofile.h"

#if PICOSID_LEAN
// The players' build (the update image): no PC reference profile and no self-test data
// (gen/pfparams.c, gen/benchdump.cpp: 280 KB of the 450). The reference's name stays, for
// the build's last-resort fallback; the rate divider is the reference's.
const char pfParamsProfile[] = "6581R4AR 3488 grue";
constexpr int PICOSID_RATE_DIV = 4;
#else
extern "C" const uint32_t pfParamsWords[];
extern "C" const char pfParamsProfile[];
#endif
extern "C" const float pfOscDAC[4096];
extern "C" const float pfEnvDAC[256];
// libstdc++'s default terminate handler prints a demangled type name: ~30 KB of demangler
// in RAM, for a failure that only stops anyway
namespace __gnu_cxx
{
void __verbose_terminate_handler() { std::abort(); }
}

namespace picosid
{
extern const size_t benchDumpCount;
extern const Write benchDump[];
}

namespace
{

constexpr uint PIN_CS = 13;
constexpr uint PIN_PHI2 = 15;
constexpr uint PIN_RW = 16;
constexpr uint PIN_RES = 17;
constexpr uint PIN_AUDIO = 26;
// the system clock: 300 MHz at 1.30 V (276 MHz was too slow for Doped Cows). The PIO programs' delays (core/buspio.h, readpio.h) are set for it.
const uint32_t SYS_KHZ = 300000;
uint32_t PWM_WRAP = 1217;               // CPU cycles per SID cycle x rateDiv - 1 (set in core 1)

// ---------------------------------------------------------------- core 0 -> core 1

// The ring (core/framering.h): lossy on the bus (core 0 never waits: frames are dropped
// and filter writes collapse into a shadow when core 1 falls behind), waiting in the
// self-test.
constexpr uint32_t RING_SIZE = 2048;    // 6 ms of frames at 1/3

volatile uint32_t ringWaits;            // core 0 waited for core 1 (the self-test only)
uint32_t ringWaitCycles;                // core 0's: CPU cycles of those waits

struct Shared
{
    picosid::RingEntry ring[RING_SIZE];
    volatile uint32_t head = 0, tail = 0;
    static void barrier() { __dmb(); }
    void waitForSpace();
};
Shared shared;

// core 0's counters, for the status line
volatile uint32_t pioStalls;            // the PIO FIFO was full: Φ2 cycles lost
volatile uint32_t busLagMax;            // the most bus words core 0 was behind the DMA
volatile uint32_t overloads;            // core 0 fell behind: the envelopes' overload rule on
volatile bool approxForce;              // 'O': the overload rule always on (the bench)
// the overload rule (pv_sid.approx): on when core 0 is this many bus words behind, off
// again below OVERLOAD_OFF. Most tunes stay under 10; the heaviest played live reached 22
// (Warped Speeds, now) and 47 (YeyuyS); Warped Speeds at 192 sat at ~200 for seconds. At
// 64 the rule came too late: the audio ring (2 ms) runs dry at ~85 behind, and Lft's Scene
// Spirit on the 8580 reached 86-109 (7 audio resyncs in 180 s). At 32: 0 and 1 in two
// 200 s runs (the full and the lean build), lag 62 and 87 at most.
constexpr uint32_t OVERLOAD_ON = 32, OVERLOAD_OFF = 8;
volatile uint32_t core0IdleCycles;      // CPU cycles core 0 found no bus word waiting
volatile uint32_t busWords;             // packed bus words read
volatile uint32_t core0Beat;            // core 0 is alive (the watchdog checks it)

// The firmware update (core/fwupdate.h, docs/firmware-update.md). Command $0E puts core 0
// into update mode (fwMode: $D41D-$D41F go to the frame collector) and asks core 1
// (fwRequest), which stops the sound for good, puts the update's buffers where the profile's
// tables were, and works on each frame. Its answers go back through fwAnswer*: core 0 alone
// shows them (showId). Every way out is a reboot.
bool fwMode;                            // core 0's
fw_rx fwRx;                             // FW_RX_OFF until core 1 has the buffer ready
volatile bool fwRequest;
volatile bool fwResetSeen;              // the C64 reset during the update
volatile uint32_t fwAnswerSeq;          // core 1: a new answer
volatile uint8_t fwAnswerNumber, fwAnswerStatus;
uint32_t fwShownSeq;                    // core 0: the answer shown
volatile bool fwConfirm;                // command $0F: core 1 confirms the firmware on trial

// The boot (main() reads it from the boot ROM). bootPartition: the partition (slot) we run
// from, or -1: no partition table (a whole-flash image, as before the slots; no update
// then). onTrial: the boot ROM started us after an update (try before you buy): we stay only
// when the C64 confirms us (command $0F) within TRIAL_US of the boot; else a plain reboot,
// and the boot ROM starts the slot we were updated from.
int bootPartition = -1;
volatile bool onTrial;
constexpr uint64_t TRIAL_US = 30u * 1000 * 1000;
uint32_t core1StartMs;                  // ms from the boot to core 1's loop (and the watchdog)
const char* bootErase = "";             // what main() did to the other slot ('i' prints it)


// the self-test
volatile bool testRequest;
volatile bool test8580;                 // 'T': the self-test with 8580 voices (speed only)

// Key 'w': core 0 logs the bus accesses as it decodes them (cycles since the previous
// access, the pins) into a ring; core 1 prints them as they come, in buscap's format (for
// firmware/host/capcompare.py), until a second 'w'. The ring is allocated only for the log.
constexpr uint32_t ACCESS_LOG_SIZE = 2048;   // 16 KB: with the output log (33 KB) in the heap's ~51 KB
uint32_t core1Stack[2048];              // in main RAM: scratch X (its default) holds the filter's code
uint32_t lastFault[6];                  // the watchdog scratch at boot (a fault's record)
volatile uint32_t voiceMute;            // keys '1'-'3': bit per voice
// command $09 (the U64 sends it while its menu has the C64 stopped: a socket's dry output
// bypasses its mixer, so a held note would go on). Set by core 0, also cleared by core 0 on
// any SID write to $D400-$D41C (sidpipe.h) or a C64 reset; core 1 fades the output.
volatile uint8_t audioMuted;
uint32_t* volatile accessLog;
volatile uint32_t accessLogCount;
volatile bool accessLogStop;            // a second 'w': print what is there
uint32_t accessLogTail;                 // core 1's next entry to print

// ---------------------------------------------------------------- the console
// printf never waits for USB: its text goes into this ring, and core 1 sends from it each
// pass as much as USB takes at once (textPump). Waiting in printf (the CDC buffer is small)
// stalled core 1 past the audio ring's ~8 ms: dropouts while the access log streamed. A
// full ring drops whole lines and says so later. Bulk dumps ('d') set textBlocking: they
// wait for room (the sound may drop out then).
constexpr uint32_t TEXT_RING = 4096;
char textRing[TEXT_RING];
uint32_t textHead, textTail;            // bytes written / sent (count on)
uint32_t textDropped;                   // bytes dropped since the last note
bool textDropping;                      // dropping up to the end of a line
bool textBlocking;

inline uint32_t textFree() { return TEXT_RING - (textHead - textTail); }

void textPump()
{
    if (!tud_cdc_connected())
    {
        textTail = textHead;    // nobody listening: gone (as stdio_usb did; 'i' repeats the boot's)
        return;
    }
    while (textTail != textHead)
    {
        const uint32_t avail = tud_cdc_write_available();
        if (avail == 0)
            break;
        const uint32_t off = textTail % TEXT_RING;
        uint32_t n = textHead - textTail;
        if (n > TEXT_RING - off)
            n = TEXT_RING - off;
        if (n > avail)
            n = avail;
        n = tud_cdc_write(textRing + off, n);
        if (n == 0)
            break;
        textTail += n;
    }
    tud_cdc_write_flush();
}

void textPut(const char* buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        textRing[(textHead + i) % TEXT_RING] = buf[i];
    textHead += len;
}

void textOut(const char* buf, int len)
{
    if (len <= 0)
        return;
    if (textBlocking)
    {
        // a dump takes longer than the watchdog's 2 s: fed meanwhile while core 0 lives
        // (a 'd' restarted the board mid-dump)
        uint32_t lastBeat = core0Beat;
        while (textFree() < uint32_t(len) && tud_cdc_connected())
        {
            tud_task();
            textPump();
#if PICOSID_BOOTSEL_FALLBACK
            const uint32_t beat = core0Beat;
            if (beat != lastBeat)
                watchdog_update();
            lastBeat = beat;
#endif
        }
    }
    if (textDropped != 0 && !textDropping && textFree() >= uint32_t(len) + 48)
    {
        char note[48];
        const int n = snprintf(note, sizeof note, "# console: %lu bytes dropped\n",
                               (unsigned long)textDropped);
        textPut(note, uint32_t(n));
        textDropped = 0;
    }
    if (textDropping || textFree() < uint32_t(len))
    {
        textDropped += uint32_t(len);
        textDropping = buf[len - 1] != '\n';     // the rest of this line goes too
        return;
    }
    textPut(buf, uint32_t(len));
}

int textIn(char* buf, int len)
{
    if (tud_cdc_connected() && tud_cdc_available())
    {
        const int n = int(tud_cdc_read(buf, uint32_t(len)));
        if (n > 0)
            return n;
    }
    return PICO_ERROR_NO_DATA;
}

stdio_driver_t textDriver = { textOut, nullptr, textIn, nullptr, nullptr
#if PICO_STDIO_ENABLE_CRLF_SUPPORT
                              , false, PICO_STDIO_DEFAULT_CRLF
#endif
};
volatile uint64_t testCycles, testCpuCycles, testWaitCycles;

// the cycle counter (DWT; per core: core 0 times the self-test)
inline volatile uint32_t& reg32(uintptr_t a) { return *reinterpret_cast<volatile uint32_t*>(a); }
inline uint32_t now() { return reg32(0xE0001004); }

// ---------------------------------------------------------------- the POT probe ('p')
//
// The PD-SID's POT X/Y lines reach GPIO 28/29 (ADC 2/3) through a network we don't know yet.
// The probe, to learn it with paddles connected: per line, the idle level (ADC, and the
// digital input), then the pin pulls the line low for 256 us (a SID's discharge) and
// releases it, and the time until the input reads high again (a SID's charge count). Core 1
// runs it with its interrupts off (up to ~4 ms per probe: the sound drops out meanwhile).
constexpr uint PIN_POTX = 28, PIN_POTY = 29;

struct PotProbe
{
    uint16_t adcIdle;           // 12-bit, the line left alone (an average of 16)
    bool idleHigh;              // the digital input before the discharge
    uint32_t riseCycles;        // CPU cycles from the release to a high input (0: never)
};

// The pull on the POT pins: 0 none, 1 up, 2 down ('u' cycles it; 'P' tries all). None: in a
// C128 a pull-down held a 470k paddle's line under the input threshold for its last quarter
// turn (255 too early); with none the paddle charges as on a SID.
int potPull = 0;
const char* const potPullName[3] = { "no pull", "pull-up", "pull-down" };

void potApplyPull(uint pin)
{
    gpio_set_pulls(pin, potPull == 1, potPull == 2);
}

uint16_t potAdc(uint pin)
{
    adc_gpio_init(pin);                         // analog: the digital input off
    adc_select_input(pin - 26);
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++)
        sum += adc_read();
    gpio_set_function(pin, GPIO_FUNC_SIO);      // digital again (input, no pulls)
    gpio_set_input_enabled(pin, true);
    potApplyPull(pin);
    gpio_set_dir(pin, GPIO_IN);
    return static_cast<uint16_t>(sum / 16);
}

PotProbe potProbe(uint pin)
{
    PotProbe r = {};
    r.adcIdle = potAdc(pin);
    r.idleHigh = gpio_get(pin);
    const uint32_t irq = save_and_disable_interrupts();
    gpio_put(pin, 0);
    gpio_set_dir(pin, GPIO_OUT);
    busy_wait_us_32(256);
    gpio_set_input_enabled(pin, true);
    gpio_set_dir(pin, GPIO_IN);
    const uint32_t t0 = now();
    const uint32_t limit = 4u * SYS_KHZ;        // 4 ms
    while (!gpio_get(pin))
        if (now() - t0 > limit)
            break;
    const uint32_t dt = now() - t0;
    restore_interrupts(irq);
    r.riseCycles = gpio_get(pin) ? dt : 0;
    return r;
}

// The passive readout: both lines' ADC level, nothing driven (no dropouts).
void potLevelPrint()
{
    printf("# pot level:  X %4.2f V   Y %4.2f V\n", potAdc(PIN_POTX) * 3.3 / 4096.,
           potAdc(PIN_POTY) * 3.3 / 4096.);
}

// One discharge curve per line: 256 us low, then the ADC at set times after the release
// (interrupts off up to 50 ms: one dropout).
void potCurvePrint()
{
    static const uint32_t at[] = { 0, 20, 50, 100, 200, 500, 1000, 2000, 5000 };
    for (uint pin : { PIN_POTX, PIN_POTY })
    {
        const uint16_t idle = potAdc(pin);
        uint16_t v[std::size(at)];
        adc_gpio_init(pin);
        potApplyPull(pin);
        adc_select_input(pin - 26);
        const uint32_t irq = save_and_disable_interrupts();
        gpio_set_function(pin, GPIO_FUNC_SIO);
        gpio_put(pin, 0);
        gpio_set_dir(pin, GPIO_OUT);
        busy_wait_us_32(256);
        gpio_set_dir(pin, GPIO_IN);
        gpio_set_function(pin, GPIO_FUNC_NULL);     // analog again
        const uint64_t t0 = time_us_64();
        for (size_t i = 0; i < std::size(at); i++)
        {
            while (time_us_64() - t0 < at[i])
                ;
            v[i] = adc_read();
        }
        // then a SID's cycle, 40 times: 256 us low, 256 us released, the ADC sampled during
        // the release (the last cycle's samples kept), and the digital input's first high
        static const uint32_t sat[] = { 16, 32, 64, 96, 128, 160, 192, 224, 250 };
        uint16_t sv[std::size(sat)];
        uint32_t highAt[40];
        for (int c = 0; c < 40; c++)
        {
            gpio_set_function(pin, GPIO_FUNC_SIO);
            gpio_put(pin, 0);
            gpio_set_dir(pin, GPIO_OUT);
            busy_wait_us_32(256);
            gpio_set_dir(pin, GPIO_IN);
            gpio_set_input_enabled(pin, true);
            const uint64_t c0 = time_us_64();
            highAt[c] = 0;
            for (size_t i = 0; i < std::size(sat); i++)
            {
                while (time_us_64() - c0 < sat[i])
                    if (!highAt[c] && gpio_get(pin))
                        highAt[c] = static_cast<uint32_t>(time_us_64() - c0) | 0x10000;
                sv[i] = adc_read();
            }
            while (time_us_64() - c0 < 256)
                ;
        }
        restore_interrupts(irq);
        potAdc(pin);                                // back to a digital input
        printf("# pot curve %c: idle %4.2f V; after one release:", pin == PIN_POTX ? 'X' : 'Y',
               idle * 3.3 / 4096.);
        for (size_t i = 0; i < std::size(at); i++)
            printf(" %luus %4.2f", static_cast<unsigned long>(at[i]), v[i] * 3.3 / 4096.);
        printf("\n#   SID cycles, the 40th:");
        for (size_t i = 0; i < std::size(sat); i++)
            printf(" %luus %4.2f", static_cast<unsigned long>(sat[i]), sv[i] * 3.3 / 4096.);
        printf("\n#   first high (us) per cycle:");
        for (int c = 0; c < 40; c++)
            if (highAt[c])
                printf(" %lu", static_cast<unsigned long>(highAt[c] & 0xffff));
            else
                printf(" -");
        printf("\n");
    }
}

// The discharge scan ('x'): 28/29 sense the socket through a diode (pull-up on), so they
// can't discharge it. Each GPIO not on a socket pin gets a 300 us pulse (high, then low);
// then the time until 28/29 read high again (2 ms limit). A switch shows as both reading low
// after the pulse and a rise that follows the paddle.
void potScanPrint()
{
    static const uint scanPins[] = { 8, 10, 11, 12, 14, 18, 19, 20, 27 };
    for (uint pin : { PIN_POTX, PIN_POTY })
    {
        gpio_init(pin);
        gpio_pull_up(pin);
    }
    printf("# pot scan (us until X/Y high; '-' never in 2 ms; at = right after the pulse):\n#  ");
    for (uint g : scanPins)
        for (int level = 1; level >= 0; level--)
        {
            gpio_init(g);
            gpio_disable_pulls(g);
            const uint32_t irq = save_and_disable_interrupts();
            gpio_put(g, level);
            gpio_set_dir(g, GPIO_OUT);
            busy_wait_us_32(300);
            const bool atX = gpio_get(PIN_POTX), atY = gpio_get(PIN_POTY);
            gpio_set_dir(g, GPIO_IN);
            const uint64_t t0 = time_us_64();
            uint32_t tx = 0, ty = 0;
            while (time_us_64() - t0 < 2000 && (!tx || !ty))
            {
                const uint32_t dt = static_cast<uint32_t>(time_us_64() - t0) + 1;
                if (!tx && gpio_get(PIN_POTX))
                    tx = dt;
                if (!ty && gpio_get(PIN_POTY))
                    ty = dt;
            }
            restore_interrupts(irq);
            printf(" %u%c:", g, level ? 'H' : 'L');
            printf(" at %d%d", atX, atY);
            if (tx) printf(" X %lu", static_cast<unsigned long>(tx)); else printf(" X -");
            if (ty) printf(" Y %lu", static_cast<unsigned long>(ty)); else printf(" Y -");
            printf(" |");
            busy_wait_us_32(3000);
        }
    printf("\n");
}

void potProbePrint()
{
    PotProbe p[2] = { potProbe(PIN_POTX), potProbe(PIN_POTY) };
    const double mhz = clock_get_hz(clk_sys) / 1e6;
    printf("# pot:");
    for (int i = 0; i < 2; i++)
    {
        const PotProbe& r = p[i];
        printf("  %c: idle %4.2f V (%s)", i ? 'Y' : 'X', r.adcIdle * 3.3 / 4096.,
               r.idleHigh ? "high" : "low");
        if (r.riseCycles)
            printf(", rise %7.1f us (%5.1f SID cycles)", r.riseCycles / mhz,
                   r.riseCycles / mhz * 0.985248);
        else
            printf(", rise:  never (4 ms)        ");
    }
    printf("\n");
}

// ---------------------------------------------------------------- core 0

PIO pio = pio0;
uint sm;

// The PIO's words go by DMA into this ring, endlessly: the FIFO alone (8 words) overflowed
// in the C64 during a player's write burst (a word every 7-24 cycles), while core 0 ran
// behind by a few writes' work. 1024 words is over 1000 SID cycles of slack even then.
constexpr uint32_t BUS_RING_WORDS = 1024;
constexpr uint32_t BUS_RING_MASK = BUS_RING_WORDS - 1;
// The DMA's ring mode needs the bus ring (4 KB) and the audio ring (8 KB) aligned to their
// size. They sit at the top of RAM, above the heap (CMakeLists.txt: PICOSID_RING_BASE, the
// heap's limit): in .bss the 8 KB alignment made .bss start at the next 8 KB boundary, and
// a little more code could cost 8 KB of heap.
constexpr uintptr_t BUS_RING_ADDR = PICOSID_RING_BASE;
constexpr uintptr_t AUDIO_RING_ADDR = PICOSID_RING_BASE + BUS_RING_WORDS * 4;
static_assert(BUS_RING_ADDR % (BUS_RING_WORDS * 4) == 0, "the bus ring's alignment");
#define busRing (*reinterpret_cast<uint32_t (*)[BUS_RING_WORDS]>(BUS_RING_ADDR))
uint busDma;

// The audio ring: core 1 writes the PWM levels, the DMA (paced by the PWM's wrap) puts one in
// the PWM's compare register per period. The fill core 1 keeps it at (AUDIO_TARGET) is sound
// held against the stalls (core 1's USB; core 0 falling behind the bus in a busy tune, then
// catching up), and it's the output's latency too: until 2026-12-20 2048 frames, 8.3 ms
// behind a real SID in the other socket. The status line's "min" (the lowest fill in each
// second) showed the stalls need far less: during Coffee Bunker, La Mer, Wonderland XII Digi
// and 8 Speed Thingy, with the console read, dips of 15-30 frames, at most 130 (0.5 ms). So
// 512 (2.1 ms; measured 2.13 ms behind the U64's 8580), no resyncs during play. A C64 reset
// drains it whatever the size (no bus clock): more resyncs then, in the silence.
constexpr uint32_t AUDIO_RING_SIZE = 4096;
#ifndef PICOSID_AUDIO_TARGET
#define PICOSID_AUDIO_TARGET 512
#endif
constexpr uint32_t AUDIO_TARGET = PICOSID_AUDIO_TARGET;
static_assert(AUDIO_TARGET >= 64 && AUDIO_TARGET <= AUDIO_RING_SIZE - 64, "audio target");
static_assert(AUDIO_RING_ADDR % (AUDIO_RING_SIZE * 2) == 0, "the audio ring's alignment");
static_assert(AUDIO_RING_ADDR + AUDIO_RING_SIZE * 2 == 0x20080000u, "the rings end RAM");
#define audioRing (*reinterpret_cast<uint16_t (*)[AUDIO_RING_SIZE]>(AUDIO_RING_ADDR))
uint audioDma;
bool audioDmaOn;                        // set once the audio DMA runs

// Around every flash erase and program (and the boot ROM's buy, which erases): core 1's
// interrupts off, and the audio DMA paused. The flash's commands go through the QMI's
// direct mode, behind the APB bridge, and stall it for microseconds at a time; the audio
// DMA's writes to the PWM (APB too) then wait, and the DMA's one write port with them, so
// the read answer's hops stop as well: the C64 reads nothing, or our answer a cycle late
// on its next fetch (that crashed a C128 during updates). Measured with a C64 polling the
// registers: erase alone and program alone both did it, flash reads and the interrupts
// off alone didn't. The PWM holds its level meanwhile (the sound is stopped then anyway).
struct FlashGuard
{
    uint32_t irq;
    bool paused;

    FlashGuard() : irq(save_and_disable_interrupts()), paused(audioDmaOn)
    {
        if (paused)
        {
            hw_clear_bits(&dma_hw->ch[audioDma].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
            busy_wait_at_least_cycles(100);     // a write already under way ends
        }
    }
    ~FlashGuard()
    {
        if (paused)
            hw_set_bits(&dma_hw->ch[audioDma].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
        restore_interrupts(irq);
    }
    FlashGuard(const FlashGuard&) = delete;
    FlashGuard& operator=(const FlashGuard&) = delete;
};

// The read path: what the registers read as (core 0 keeps it current), served by PIO1's
// reader and three DMA channels without the CPU; PIO2's write watcher keeps the bus value
// (core/readpio.h).
picosid::SidRegs sidRegs;

// core 0: core 1's latest answer onto $D41D-$D41F
inline void fwPoll()
{
    const uint32_t seq = fwAnswerSeq;
    if (seq == fwShownSeq)
        return;
    __dmb();
    fwShownSeq = seq;
    sidRegs.showId(FW_ANSWER, fwAnswerNumber, fwAnswerStatus);
}

// (the entries volatile: the DMA reads them, and the fake OSC3 sets one for a while only)
alignas(128) const volatile uint8_t* volatile readTable[32];    // where each register's byte is
PIO readPio = pio1, writePio = pio2;
uint readSm, readPtrDma, readEntryDma, readByteDma, writeSm, writeDma;

// The fake OSC3 (core/fake3.h): a second write-watcher SM gives core 1 every write, in an
// interrupt. When voice 3's test bit is released, the interrupt follows Φ2 for FAKE_CYCLES
// cycles and serves OSC3 itself (residfp's values: SID-model detection reads them a few
// cycles after the write, long before core 0 has seen it); then core 0's again. A write
// meanwhile ends it.
constexpr uint32_t FAKE_CYCLES = 128;
uint regSm;
fake3 fake;
volatile uint8_t fakeByte;
const int16_t* fakeWaves;
const int16_t* volatile fakePulldowns;
uint8_t fakeIs6581 = 1;                 // the active profile's chip (buildProfile)
volatile uint32_t fakeRuns, fakeCut, fakeIrqs, fakeWords, fakeLast;

void fakeRun()
{
    const uint32_t phi = 1u << PIN_PHI2;
    // now in the write's cycle: its Φ2 high, or the low after it (the interrupt comes
    // ~0.1 us after the push, which is ~0.33 us into the high phase)
    uint8_t v = fake3_osc3(&fake, 1);
    while (sio_hw->gpio_in & phi)
        ;
    fakeByte = v;
    readTable[0x1b] = &fakeByte;
    fakeRuns = fakeRuns + 1;
    // the value for the next cycle goes in while Φ2 is low (the reads are in the high phase)
    for (uint32_t n = 2; n <= FAKE_CYCLES; n++)
    {
        v = fake3_osc3(&fake, n);
        while (!(sio_hw->gpio_in & phi))
            ;
        while (sio_hw->gpio_in & phi)
            ;
        if (!pio_sm_is_rx_fifo_empty(writePio, regSm))
        {
            fakeCut = fakeCut + 1;
            break;
        }
        fakeByte = v;
    }
    readTable[0x1b] = &sidRegs.file[0x1b];
}

// The U64's picosid detection, in the PD-SID's protocol (1541ultimate,
// software/u64/sid_device_pdsid.cc): it writes
// 'P' to $D41D and 'D' to $D41E, then reads $D41E ('S' = a PD-SID) and $D41F (bit 0: the
// chip, 0 = 6581, 1 = 8580), a few microseconds later. Answered in the write interrupt (core
// 0 learns of writes too late), until the next write. $D41D still reads the bus value, so it
// never reads 'S'. Writes to $D41F that set the chip are ignored.
const uint8_t pdAnswer = 'S';
volatile uint8_t pdModel;
uint8_t pdState;                        // 0, 1: got 'P' on $1D, 2: answering

inline void pdWrite(int reg, uint8_t v)
{
    if (pdState == 2)
    {
        readTable[0x1e] = &sidRegs.busByte;
        readTable[0x1f] = &sidRegs.busByte;
        pdState = 0;
    }
    if (reg == 0x1d)
        pdState = v == 'P' ? 1 : 0;
    else if (reg == 0x1e && pdState == 1 && v == 'D')
    {
        pdModel = fakeIs6581 ? 0 : 1;
        readTable[0x1e] = &pdAnswer;
        readTable[0x1f] = &pdModel;
        pdState = 2;
    }
    else if (reg == 0x1e || reg == 0x1f)
        pdState = 0;
}

void fakeIrq()
{
    fakeIrqs = fakeIrqs + 1;
    while (!pio_sm_is_rx_fifo_empty(writePio, regSm))
    {
        const uint32_t w = writePio->rxf[regSm];
        fakeWords = fakeWords + 1;
        fakeLast = w;
        // not in update mode: there 'D' to $D41E starts every data frame, and a frame
        // ending in 'P' would turn $D41E/$D41F into the detect answer (and back to the
        // bus value, not the update's answer)
        if (!fwMode)
            pdWrite(static_cast<int>((w >> 8) & 31), static_cast<uint8_t>(w));
        if (fake3_write(&fake, static_cast<int>((w >> 8) & 31), static_cast<uint8_t>(w),
                        fakeIs6581, fakeWaves, fakePulldowns))
            fakeRun();
    }
}

/// on core 1: its interrupt
void fakeStart()
{
    const uint irq = pio_get_irq_num(writePio, 0);
    pio_set_irqn_source_enabled(writePio, 0, pio_get_rx_fifo_not_empty_interrupt_source(regSm), true);
    irq_set_exclusive_handler(irq, fakeIrq);
    irq_set_priority(irq, 0);
    irq_set_enabled(irq, true);
}

void readStart()
{
    sidRegs.table = readTable;
    sidRegs.hwWrites = true;
    sidRegs.init(fakeIs6581 != 0);     // the active profile's chip (buildProfile ran)
    for (int r = 0; r < 32; r++)
        readTable[r] = (r >= 0x19 && r <= 0x1c) ? &sidRegs.file[r] : &sidRegs.busByte;
    uint16_t prog[READPIO_LENGTH];
    readpio_build(prog, PIN_PHI2);
    pio_program_t program = {};
    program.instructions = prog;
    program.length = READPIO_LENGTH;
    program.origin = -1;
    const uint offset = pio_add_program(readPio, &program);
    readSm = pio_claim_unused_sm(readPio, true);
    // D0-D7 to PIO1 (inputs until a read; PIO0's sampler still sees them)
    for (uint p = 0; p < 8; p++)
        pio_gpio_init(readPio, p);
    pio_sm_set_consecutive_pindirs(readPio, readSm, 0, 8, false);
    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, offset, offset + program.length - 1);
    sm_config_set_in_pins(&c, 0);
    sm_config_set_out_pins(&c, 0, 8);
    sm_config_set_jmp_pin(&c, PIN_RW);
    sm_config_set_in_shift(&c, false, false, 32);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_clkdiv(&c, 1.f);
    pio_sm_init(readPio, readSm, offset, &c);

    // three hops, each started by the one before: the pushed address of the table entry,
    // the entry (the byte's address), the byte
    readPtrDma = dma_claim_unused_channel(true);
    readEntryDma = dma_claim_unused_channel(true);
    readByteDma = dma_claim_unused_channel(true);
    dma_channel_config b = dma_channel_get_default_config(readByteDma);
    channel_config_set_transfer_data_size(&b, DMA_SIZE_8);
    channel_config_set_read_increment(&b, false);
    channel_config_set_write_increment(&b, false);
    channel_config_set_high_priority(&b, true);
    dma_channel_configure(readByteDma, &b, &readPio->txf[readSm], &sidRegs.busByte, 1, false);
    dma_channel_config e = dma_channel_get_default_config(readEntryDma);
    channel_config_set_transfer_data_size(&e, DMA_SIZE_32);
    channel_config_set_read_increment(&e, false);
    channel_config_set_write_increment(&e, false);
    channel_config_set_high_priority(&e, true);
    dma_channel_configure(readEntryDma, &e, &dma_hw->ch[readByteDma].al3_read_addr_trig,
                          readTable, 1, false);
    dma_channel_config a = dma_channel_get_default_config(readPtrDma);
    channel_config_set_transfer_data_size(&a, DMA_SIZE_32);
    channel_config_set_read_increment(&a, false);
    channel_config_set_write_increment(&a, false);
    channel_config_set_high_priority(&a, true);
    channel_config_set_dreq(&a, pio_get_dreq(readPio, readSm, false));
    dma_channel_configure(readPtrDma, &a, &dma_hw->ch[readEntryDma].al3_read_addr_trig,
                          &readPio->rxf[readSm], dma_encode_endless_transfer_count(), true);

    pio_sm_put(readPio, readSm, reinterpret_cast<uintptr_t>(readTable) >> 7);
    pio_sm_set_enabled(readPio, readSm, true);

    // the write watcher: each written byte into busByte
    uint16_t wprog[WRITEPIO_LENGTH];
    writepio_build(wprog, PIN_PHI2);
    pio_program_t wp = {};
    wp.instructions = wprog;
    wp.length = WRITEPIO_LENGTH;
    wp.origin = -1;
    const uint woffset = pio_add_program(writePio, &wp);
    writeSm = pio_claim_unused_sm(writePio, true);
    pio_sm_config wc = pio_get_default_sm_config();
    sm_config_set_wrap(&wc, woffset, woffset + wp.length - 1);
    sm_config_set_in_pins(&wc, 0);
    sm_config_set_jmp_pin(&wc, PIN_RW);
    sm_config_set_in_shift(&wc, false, false, 32);
    sm_config_set_out_shift(&wc, true, false, 32);
    sm_config_set_clkdiv(&wc, 1.f);
    pio_sm_init(writePio, writeSm, woffset, &wc);
    writeDma = dma_claim_unused_channel(true);
    dma_channel_config w = dma_channel_get_default_config(writeDma);
    channel_config_set_transfer_data_size(&w, DMA_SIZE_8);
    channel_config_set_read_increment(&w, false);
    channel_config_set_write_increment(&w, false);
    channel_config_set_dreq(&w, pio_get_dreq(writePio, writeSm, false));
    dma_channel_configure(writeDma, &w, &sidRegs.busByte, &writePio->rxf[writeSm],
                          dma_encode_endless_transfer_count(), true);
    pio_sm_set_enabled(writePio, writeSm, true);
    // the fake OSC3's watcher: the same program
    regSm = pio_claim_unused_sm(writePio, true);
    pio_sm_init(writePio, regSm, woffset, &wc);
    pio_sm_set_enabled(writePio, regSm, true);
}

// the next word the DMA writes
inline uint32_t busRingWritePos()
{
    return ((dma_hw->ch[busDma].write_addr - reinterpret_cast<uintptr_t>(busRing)) >> 2) &
           BUS_RING_MASK;
}

void pioStart()
{
    // one word per SID access or per 32 idle cycles (core/buspio.h; checked on the PC by
    // firmware/host/piosim.py)
    uint16_t prog[BUSPIO_LENGTH];
    buspio_build(prog, PIN_PHI2);
    pio_program_t program = {};
    program.instructions = prog;
    program.length = BUSPIO_LENGTH;
    program.origin = -1;
    const uint offset = pio_add_program(pio, &program);   // relocates the JMP targets
    sm = pio_claim_unused_sm(pio, true);
    pio_sm_config c = pio_get_default_sm_config();
    sm_config_set_wrap(&c, offset, offset + program.length - 1);
    sm_config_set_in_pins(&c, 0);
    sm_config_set_jmp_pin(&c, PIN_CS);
    sm_config_set_in_shift(&c, true, true, 32);     // right: the counter ends up on top
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, 1.f);
    pio_sm_init(pio, sm, offset, &c);

    busDma = dma_claim_unused_channel(true);
    dma_channel_config d = dma_channel_get_default_config(busDma);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_32);
    channel_config_set_read_increment(&d, false);
    channel_config_set_write_increment(&d, true);
    channel_config_set_ring(&d, true, 12);          // the write address wraps at 4 KB
    channel_config_set_dreq(&d, pio_get_dreq(pio, sm, false));
    dma_channel_configure(busDma, &d, busRing, &pio->rxf[sm], dma_encode_endless_transfer_count(),
                          true);
    pio_sm_set_enabled(pio, sm, true);
}

void Shared::waitForSpace()
{
    ringWaits++;
    const uint32_t t0 = now();
    while (head - tail >= RING_SIZE)
        ;
    ringWaitCycles += now() - t0;
}

// core 0's sink: the ring, plus the configuration protocol on $D41D-$D41F
struct RingSink : picosid::RingProducer<RING_SIZE, Shared>
{
    uint32_t frameCount = 0;

    void frame(const int32_t v[3], const uint8_t env[3])
    {
        const uint32_t mute = voiceMute;
        if (mute)
        {
            // keys '1'-'3': a muted voice's envelope reads 0 for the filter
            uint8_t e[3] = { env[0], env[1], env[2] };
            for (int i = 0; i < 3; i++)
                if (mute & (1u << i))
                    e[i] = 0;
            RingProducer::frame(v, e);
        }
        else
            RingProducer::frame(v, env);
        if ((++frameCount & 1023) == 0)
            core0Beat++;        // the self-test doesn't pass the bus loop
    }
    void config(int reg, uint8_t value);
};

// The configuration: core 0's (it sees the writes). A completed command goes to core 1
// through a mailbox, not the ring (the ring may be dropping): a copy of the settings
// (seqlock) and a counter per event.
sidconfig cfg;

struct Mailbox
{
    volatile uint32_t seq;
    sc_settings s;
    uint8_t potRaw;
    volatile uint32_t count[8];
};
Mailbox mailbox;

void RingSink::config(int reg, uint8_t value)
{
    if (fwMode)
    {
        // a frame complete: busy until core 1's answer
        if (fw_rx_write(&fwRx, reg, value))
            sidRegs.showId(FW_ANSWER, fwRx.buf[0], FW_ST_BUSY);
        return;
    }
    const int ev = sc_write(&cfg, reg, value);
    if (ev == SC_EV_NONE)
        return;
    if (ev == SC_EV_UPDATE)
    {
        fwMode = true;
        audioMuted = true;
        sidRegs.showId(FW_ANSWER, 0, FW_ST_BUSY);  // until core 1 is ready
        __dmb();
        fwRequest = true;
        return;
    }
    if (ev == SC_EV_CONFIRM)
    {
        sidRegs.showId(FW_ANSWER, SC_CMD_CONFIRM, FW_ST_BUSY);  // until core 1's answer
        __dmb();
        fwConfirm = true;
        return;
    }
    if (ev == SC_EV_MUTE || ev == SC_EV_UNMUTE)
    {
        audioMuted = ev == SC_EV_MUTE;
        return;
    }
    if (ev == SC_EV_PICOSID)
    {
        // the active profile's chip (the new one's during a switch)
        sidRegs.showId(SC_ID_SIGN, fakeIs6581 ? SC_ID_6581 : SC_ID_8580, SC_ID_VERSION);
        return;
    }
    if (ev == SC_EV_SHOW)
    {
        // command $08: 'P', the item, its value (until the next SID write)
        sidRegs.showId(SC_ID_SIGN, cfg.showItem, sc_show_value(&cfg, cfg.showItem));
        return;
    }
    mailbox.seq = mailbox.seq + 1;      // odd: being written
    __dmb();
    mailbox.s = cfg.s;
    mailbox.potRaw = cfg.potRaw;
    __dmb();
    mailbox.seq = mailbox.seq + 1;
    mailbox.count[ev & 7] = mailbox.count[ev & 7] + 1;
}

// The flash as stored (the PD-SID's RP2354A has 2 MB), whatever slot we run from. Booted from
// a partition, the boot ROM maps only that partition at 0x10000000 (QMI ATRANS0-3, as big as
// the partition) and a read past it is a bus fault: so the settings sector and the other
// slot are read through window 1 (0x10400000), which mapRawFlash maps to the whole flash
// from offset 0. Without a partition table the same window works too. Writes
// (flash_range_*) take flash offsets and need no window.
constexpr uint32_t FLASH_BYTES = 2u * 1024 * 1024;
constexpr uintptr_t FLASH_RAW = XIP_NOCACHE_NOALLOC_BASE + 0x400000;

void mapRawFlash()
{
    qmi_hw->atrans[1] = (0u << QMI_ATRANS1_BASE_LSB) |
                        ((FLASH_BYTES / FLASH_SECTOR_SIZE) << QMI_ATRANS1_SIZE_LSB);
}

// The saved settings: a log in the flash's second-to-last sector. The last sector is left
// alone (the original firmware's settings may live there, so restoring it finds them). All
// code runs from RAM, so programming the flash doesn't stop core 0; core 1 waits for it (a
// page: ~1 ms; an erase, when the sector is full: ~50 ms).
constexpr uint32_t SETTINGS_OFFSET = FLASH_BYTES - 2 * FLASH_SECTOR_SIZE;

void settingsProgram(void*, uint32_t off, const uint8_t page[SL_PAGE])
{
    FlashGuard guard;
    flash_range_program(SETTINGS_OFFSET + off, page, SL_PAGE);
}

void settingsErase(void*)
{
    FlashGuard guard;
    flash_range_erase(SETTINGS_OFFSET, FLASH_SECTOR_SIZE);
}

const sl_flash settingsFlash = {
    reinterpret_cast<const uint8_t*>(FLASH_RAW + SETTINGS_OFFSET),
    settingsProgram, settingsErase, nullptr,
};

void printSettings(const sc_settings& s, int potRaw)
{
    printf("# settings: profile %u (model %s; defaults 6581 %u, 8580 %u), sample loudness %u%s, "
           "POT modes X %u Y %u%s (trim %d), calibration X %u-%u Y %u-%u\n", s.profile,
           s.model ? "8580" : "6581", s.modelProfile[0], s.modelProfile[1], s.sampleLevel,
           s.sampleLevel == SC_SAMPLE_AS_CHIP ? " (as the chip)" : " dB", s.potMode[0],
           s.potMode[1], potRaw ? " (raw readout)" : "", s.potTrim, s.cal[0][0], s.cal[0][1], s.cal[1][0],
           s.cal[1][1]);
}

RingSink sink;
picosid::VoicePipe<RingSink> core0;     // integer sums: the filter applies the envelope

// SID cycles per frame: the filter's rate divider, from the profile's parameters
#if PICOSID_LEAN
int rateDiv() { return PICOSID_RATE_DIV; }
#else
const pf6581_params* reference();
int rateDiv() { return reference()->rateDiv; }
#endif
rc_matrix_t waves;
// The active chip's combined-waveform pulldowns, one table refilled in place on a chip (or
// strength) change: a switch never allocates them. A 6581 -> 8580 switch did, and the
// 40 KB block wasn't there after a build (the arena fragmented), so it faulted. The table is
// taken from the heap once, after the power-on build: as a static array its 40 KB were
// missing during that build too, which then ran out of heap (a boot crash, to BOOTSEL).
// Core 0 plays on while the table is refilled: combined waveforms are off for those ms.
int16_t* pulldowns;
int pulldownKind = -1;                  // 0-2: a 6581's weak/average/strong, 3: an 8580's
// the self-test's: set by 't' on core 1 (the static table when it holds the test's, else
// 40 KB of heap for the test's time only), dropped once core 0 is done with them
const int16_t* testPulldowns;
rc_matrix_t testPulldownsHeap;

// ---------------------------------------------------------------- the POT measurement ('m')
//
// As a SID does: drive POT X/Y (GPIO 28/29) low for ~256 Phi2 cycles, release, and count
// Phi2 cycles until the pin reads high, the same pin driving and sensing, no pulls. One SM per pot on
// PIO0 (it has room; the bus sampler there only reads pins). It runs from power-on; 'm' stops
// it, and starts it again printing the counts 4 times a second.
//
// The board's input threshold is higher than a SID's: a 470k paddle in a C128 took ~340
// cycles at its end where a SID reaches 255, so the counts are scaled (POT_SCALE / 256 =
// 0.82: 255 at ~311 counts, some spare before the paddle's end so it surely reaches $FF)
// and the window is 340 cycles (the measurement period stays near the SID's 512).
// $D419/$D41A get the scaled count, at most 255.
//
// Per axis, from its POT mode (protocol commands $04/$05): Atari 1M paddles charge about
// twice as slowly as Commodore ones (~520k), so their scale is half (and the window, which
// follows the scale, about twice as long). As a SID, Commodore and (for now) calibrated: the Commodore window and scale.
// The range trim (-10..+10, command $0D) moves the scale ~2% a step: up, $FF comes earlier
// in the turn; down, more spare before it.
uint32_t potWindow[2] = { 340, 340 };       // Phi2 cycles counted after the release
uint32_t potScale[2] = { 210, 210 };        // the count's scale to a SID's, /256
bool potWide;                               // 'M': both windows 4095 (a test: the raw counts)

void potSetModes(const uint8_t mode[2], int trim)
{
    for (int i = 0; i < 2; i++)
    {
        const bool atari = mode[i] == SC_POT_ATARI;
        potScale[i] = static_cast<uint32_t>((atari ? 105 : 210) * (50 + trim) / 50);
        // the window: the count that scales to 255, and some more (a trim down needs a
        // longer one, or 255 is never reached): 340 for Commodore, 651 for Atari at trim 0
        potWindow[i] = potWide ? 4095 : 255u * 256u / potScale[i] + 30u;
    }
}
constexpr uint POT_PROG_LENGTH = 15;
uint potOffset = ~0u, potSm[2];
bool potRunning;

void potPioBuild(uint16_t* p)
{
    // .wrap_target: discharge, 32 x 8 Phi2 cycles
    p[0] = pio_encode_set(pio_pindirs, 1);
    p[1] = pio_encode_set(pio_x, 31);
    p[2] = pio_encode_set(pio_y, 7);                    // outer:
    p[3] = pio_encode_wait_gpio(false, PIN_PHI2);       // inner:
    p[4] = pio_encode_wait_gpio(true, PIN_PHI2);
    p[5] = pio_encode_jmp_y_dec(3);
    p[6] = pio_encode_jmp_x_dec(2);
    // released: count down the window (the OSR, set once by the CPU) until the pin is high
    p[7] = pio_encode_set(pio_pindirs, 0);
    p[8] = pio_encode_mov(pio_x, pio_osr);
    p[9] = pio_encode_wait_gpio(false, PIN_PHI2);       // count:
    p[10] = pio_encode_wait_gpio(true, PIN_PHI2);
    p[11] = pio_encode_jmp_pin(13);
    p[12] = pio_encode_jmp_x_dec(9);
    // what's left of the window (all ones: never high), then the next discharge
    p[13] = pio_encode_mov(pio_isr, pio_x);
    p[14] = pio_encode_push(false, false);
    // .wrap
}

void potPioStart()
{
    if (potOffset == ~0u)
    {
        uint16_t prog[POT_PROG_LENGTH];
        potPioBuild(prog);
        pio_program_t program = {};
        program.instructions = prog;
        program.length = POT_PROG_LENGTH;
        program.origin = -1;
        potOffset = pio_add_program(pio, &program);     // relocates the JMP targets
        for (int i = 0; i < 2; i++)
            potSm[i] = pio_claim_unused_sm(pio, true);
    }
    for (int i = 0; i < 2; i++)
    {
        const uint pin = i ? PIN_POTY : PIN_POTX;
        const uint s = potSm[i];
        pio_sm_set_enabled(pio, s, false);
        pio_gpio_init(pio, pin);
        potApplyPull(pin);              // 'u' picks it (a test: the line rests below the
                                        // input threshold with no pull)
        pio_sm_config c = pio_get_default_sm_config();
        sm_config_set_wrap(&c, potOffset, potOffset + POT_PROG_LENGTH - 1);
        sm_config_set_set_pins(&c, pin, 1);
        sm_config_set_jmp_pin(&c, pin);
        // (no FIFO join: the window goes in through the TX FIFO)
        sm_config_set_clkdiv(&c, 1.f);
        pio_sm_init(pio, s, potOffset, &c);
        pio_sm_exec(pio, s, pio_encode_set(pio_pins, 0));   // drives low when out
        pio_sm_put(pio, s, potWindow[i]);
        pio_sm_exec(pio, s, pio_encode_pull(false, true));
        pio_sm_set_enabled(pio, s, true);
    }
    potRunning = true;
}

void potPioStop()
{
    for (int i = 0; i < 2; i++)
    {
        pio_sm_set_enabled(pio, potSm[i], false);
        pio_sm_exec(pio, potSm[i], pio_encode_set(pio_pindirs, 0));
        const uint pin = i ? PIN_POTY : PIN_POTX;
        gpio_init(pin);                 // a plain input again, no pulls
        gpio_disable_pulls(pin);
    }
    sidRegs.pots(0xff, 0xff);
    potRunning = false;
}

struct PotStats
{
    uint32_t last, min, max, n, never;
};
PotStats potStats[2];

/// The value a POT register shows, steadied. Each line is measured ~1600 times a second; a
/// program reads it once a frame. A jump past the threshold shows at once (a paddle turned
/// fast, or the C64 switching the lines to the other control port, which a game reads within
/// a measurement or two: averaging across it would mix the ports); smaller changes are
/// averaged over 16 measurements (~10 ms). The threshold grows with the value: near 255 the
/// line charges slowly and its noise moves the crossing by up to ~5 counts (a C128, 470k).
struct PotSteady
{
    uint8_t shown = 255;
    uint16_t sum = 0;
    uint8_t n = 0;
    void update(uint32_t v)
    {
        const int d = static_cast<int>(v) - shown;
        const int jump = 4 + (shown >> 5);
        if (d >= jump || d <= -jump)
        {
            shown = static_cast<uint8_t>(v);
            sum = 0;
            n = 0;
            return;
        }
        sum = static_cast<uint16_t>(sum + v);
        if (++n == 16)
        {
            shown = static_cast<uint8_t>((sum + 8) >> 4);
            sum = 0;
            n = 0;
        }
    }
};
PotSteady potSteady[2];

/// drains both FIFOs: the counts (Phi2 cycles from the release to the first high) into the
/// stats and, scaled and steadied, $D419/$D41A
void potPioPoll()
{
    for (int i = 0; i < 2; i++)
    {
        PotStats& st = potStats[i];
        while (!pio_sm_is_rx_fifo_empty(pio, potSm[i]))
        {
            const uint32_t left = pio_sm_get(pio, potSm[i]);
            const bool never = left == 0xffffffffu;
            if (never)
            {
                st.never++;
                st.last = potWindow[i] + 1;
            }
            else
                st.last = potWindow[i] - left + 1;
            if (st.n == 0 || st.last < st.min)
                st.min = st.last;
            if (st.n == 0 || st.last > st.max)
                st.max = st.last;
            st.n++;
            // never charged within the window (no paddle, or past its end): 255, as a SID
            potSteady[i].update(never ? 255 : std::min<uint32_t>(st.last * potScale[i] >> 8, 255));
        }
    }
    sidRegs.pots(potSteady[0].shown, potSteady[1].shown);
}

void potPioPrint()
{
    printf("# pot pio:");
    for (int i = 0; i < 2; i++)
    {
        PotStats& st = potStats[i];
        printf("  %c %4lu (%4lu-%4lu, %lu, %lu never)", i ? 'Y' : 'X', (unsigned long)st.last,
               (unsigned long)st.min, (unsigned long)st.max, (unsigned long)st.n,
               (unsigned long)st.never);
        st = PotStats{ st.last, 0, 0, 0, 0 };
    }
    printf("\n");
}

// ---------------------------------------------------------------- the chip profile

// The profile in use, built from residfp's model at power-on and on a switch (core/
// pfprofile.h; its code runs from flash). gen/pfparams.c, in flash, is the PC's build of
// one profile: the self-test's, and the check that the board builds it the same.
// either chip's block, in one place (the 8580's is the smaller)
union BuiltBlock
{
    pf6581_params p6;
    pf8580_params p8;
};
static_assert(sizeof(pf8580_params) <= sizeof(pf6581_params), "the 6581's block is the arena");
BuiltBlock built;
float builtOsc[4096], builtEnv[256];
int activeProfile = -1;
volatile bool active8580;               // the active profile is an 8580's
int referenceProfile = -1;              // pfParamsProfile's number
uint32_t buildMs;
int buildDiff = -1;                     // bytes differing from the reference (-1: not it)
volatile bool tablesChanged;            // core 1 -> core 0: new voice DACs and pulldowns
volatile bool pulldownsDropRequest;     // core 1 -> core 0: let go of the pulldowns (a build)
volatile bool pulldownsDropped;         // core 0 -> core 1: done

#if !PICOSID_LEAN
const pf6581_params* reference() { return reinterpret_cast<const pf6581_params*>(pfParamsWords); }
#endif

/// the profile's pulldowns into the static table (only when they differ from what it holds)
void fillPulldownsFor(int profile)
{
    static const reSIDfp::CombinedWaveforms cws[3] = { reSIDfp::WEAK, reSIDfp::AVERAGE,
                                                       reSIDfp::STRONG };
    const int c = pf_profile_combined(profile);
    const int kind = pf_profile_is8580(profile) ? 3 : c < 0 || c > 2 ? 1 : c;
    // the build's residfp SID (setChipModel) left its pulldowns in residfp's cache: 40 KB
    // nobody uses now. Freed first, or our table doesn't fit (a boot crash, to BOOTSEL)
    reSIDfp::WaveformCalculator::dropUnusedPulldownTables();
    if (!pulldowns)
        pulldowns = static_cast<int16_t*>(std::malloc(5 * 4096 * sizeof(int16_t)));
    if (!pulldowns)
        panic("no heap for the pulldowns");
    if (kind != pulldownKind)
    {
        if (kind == 3)
            reSIDfp::WaveformCalculator::fillPulldownTable(reSIDfp::CSG8580, reSIDfp::AVERAGE, pulldowns);
        else
            reSIDfp::WaveformCalculator::fillPulldownTable(reSIDfp::MOS6581, cws[kind], pulldowns);
        pulldownKind = kind;
    }
    fakePulldowns = pulldowns;
}

// During a build on core 1 (a switch while running): every 1024 table entries, the
// watchdog (while core 0 is alive) and USB get their turn
bool buildFeeds;
#if PICOSID_HEAP_TRACE
// test: USB kept alive for 5 s so the lines get out (a switch that ran out of heap hung)
void tracePump()
{
    const uint32_t t0 = time_us_32();
    while (time_us_32() - t0 < 5000000u)
    {
        tud_task();
        textPump();
        watchdog_update();
    }
}
} // namespace
// the SDK's panic (PICO_PANIC_FUNCTION; its malloc panics when the heap runs out): the
// message and the heap, out over USB, then a halt
extern "C" void tracePanic(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("# PANIC: ");
    vprintf(fmt, ap);
    va_end(ap);
    const struct mallinfo m = mallinfo();
    printf("\n# heap: arena %lu, in use %lu, free %lu, sbrk room %lu\n", (unsigned long)m.arena,
           (unsigned long)m.uordblks, (unsigned long)m.fordblks,
           (unsigned long)(reinterpret_cast<uintptr_t>(&__HeapLimit) - reinterpret_cast<uintptr_t>(&__end__) - m.arena));
    for (;;)
        tracePump();
}
namespace {
#endif

void buildProgress()
{
    static uint32_t n, lastBeat;
    if (!buildFeeds || (++n & 1023) != 0)
        return;
#if PICOSID_BOOTSEL_FALLBACK
    const uint32_t beat = core0Beat;
    if (beat != lastBeat)
        watchdog_update();
    lastBeat = beat;
#endif
    tud_task();
    textPump();
#if PICOSID_HEAP_TRACE
    // test: the heap during a build (a switch that runs out of it)
    {
        const struct mallinfo m = mallinfo();
        printf("# build heap: arena %lu, in use %lu, free %lu, sbrk room %lu\n",
               (unsigned long)m.arena, (unsigned long)m.uordblks, (unsigned long)m.fordblks,
               (unsigned long)(reinterpret_cast<uintptr_t>(&__HeapLimit) - reinterpret_cast<uintptr_t>(&__end__) - m.arena));
    }
#endif
}

/// builds the profile into built (the filter must not be running on it)
void buildProfile(int profile)
{
    const uint32_t t0 = time_us_32();
    bool is8580 = pf_profile_is8580(profile);
    std::memset(&built, 0, sizeof built);
#if PICOSID_BUILD_PROFILES
    reSIDfp_sampledProgress(buildProgress);
    const bool ok = is8580
        ? pf_build_profile8580(pf_profile8580_index(profile), &built.p8, builtOsc, builtEnv, rateDiv())
        : pf_build_profile(profile, &built.p6, builtOsc, builtEnv, rateDiv());
#else
    const bool ok = false;      // this build: the PC's reference only
#endif
#if PICOSID_LEAN
    if (!ok)
    {
        // can't happen with residfp's own profiles: the reference profile built, then
        if (profile == referenceProfile || referenceProfile < 0)
            panic("profile %d: no build", profile);
        buildProfile(referenceProfile);
        return;
    }
    buildMs = (time_us_32() - t0 + 500) / 1000;
    buildDiff = -1;                     // no PC build to compare with
#else
    if (!ok)
    {
        // can't happen with residfp's own profiles: the PC's build, then
        std::memcpy(&built.p6, reference(), sizeof built.p6);
        std::memcpy(builtOsc, pfOscDAC, sizeof builtOsc);
        std::memcpy(builtEnv, pfEnvDAC, sizeof builtEnv);
        profile = referenceProfile;
        is8580 = false;
    }
    buildMs = (time_us_32() - t0 + 500) / 1000;
    buildDiff = -1;
    if (profile == referenceProfile)
    {
        buildDiff = 0;
        auto count = [](const void* a, const void* b, size_t n) {
            const uint8_t* x = static_cast<const uint8_t*>(a);
            const uint8_t* y = static_cast<const uint8_t*>(b);
            int d = 0;
            for (size_t i = 0; i < n; i++)
                d += x[i] != y[i];
            return d;
        };
        buildDiff = count(&built.p6, reference(), sizeof built.p6) +
                    count(builtOsc, pfOscDAC, sizeof builtOsc) + count(builtEnv, pfEnvDAC, sizeof builtEnv);
    }
#endif
    fillPulldownsFor(profile);
    fakeIs6581 = is8580 ? 0 : 1;
    active8580 = is8580;
    activeProfile = profile;
}

/// the built block and its voice DACs as hex lines, for host/pfdump.py (then pfcompare.py)
void dumpProfile()
{
    textBlocking = true;        // 185 KB of text: wait for USB (the sound may drop out)
    printf("# dump: profile %d \"%s\"\n", activeProfile, pf_profile_name(activeProfile));
    auto out = [](const void* data, size_t n, size_t base) {
        const uint8_t* b = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < n; i += 64)
        {
            printf("D %06x ", (unsigned)(base + i));
            for (size_t k = i; k < i + 64 && k < n; k++)
                printf("%02x", b[k]);
            printf("\n");
            if ((i & 4095) == 0)
                tud_task();
        }
    };
    // the active chip's block (an 8580's: pfcompare.py --8580)
    const size_t size = active8580 ? sizeof built.p8 : sizeof built.p6;
    out(&built, size, 0);
    out(builtOsc, sizeof builtOsc, size);
    out(builtEnv, sizeof builtEnv, size + sizeof builtOsc);
    printf("# dump end\n");
    while (textTail != textHead && tud_cdc_connected())     // sent, so the next lines fit
    {
        tud_task();
        textPump();
    }
    textBlocking = false;
}

void printProfile()
{
    const struct mallinfo m = mallinfo();
    printf("# heap: %lu bytes in use, %lu free in the arena\n", (unsigned long)m.uordblks,
           (unsigned long)m.fordblks);
    printf("# profile %d \"%s\" (%s): built in %lu ms%s\n", activeProfile, pf_profile_name(activeProfile),
           active8580 ? "8580" : "6581",
           (unsigned long)buildMs,
           buildDiff < 0 ? "" : buildDiff == 0 ? ", identical to the PC's build" : ", DIFFERS from the PC's build");
    if (buildDiff > 0)
        printf("# profile build: %d bytes differ\n", buildDiff);
}

void selfTest()
{
#if PICOSID_LEAN
    // no self-test in the players' build ('t' isn't offered)
#else
    // the self-test waits for core 1 (every frame counts for the hash)
    sink.lossy = false;
    // core 1 counts the test's frames from here (not the bus's, still in the ring)
    sink.marker(picosid::RK_TEST_START);
    // as the host bench: the reference profile, fresh voices, the dump from cycle 0
    // the 6581: the PC's reference profile's DACs; the 8580: the active 8580 profile's
    if (test8580)
        core0.init(&sink, builtOsc, builtEnv, (*waves)[0], testPulldowns, rateDiv(), false);
    else
        core0.init(&sink, pfOscDAC, pfEnvDAC, (*waves)[0], testPulldowns, rateDiv());
    core0.regs = nullptr;               // the C64 keeps reading the file it had
    core0.reset();
    core0.pv.approx = approxForce;
    ringWaitCycles = 0;
#ifdef PV_TIMING
    pv_t_pre = pv_t_wave = pv_t_env = 0;
    pv_t_fall = pv_n_sync = pv_n_ring0 = 0;
    memset(pv_t_w, 0, sizeof pv_t_w);
    memset(pv_t_e, 0, sizeof pv_t_e);
    memset(pv_n_path, 0, sizeof pv_n_path);
    memset(pv_n_branch, 0, sizeof pv_n_branch);
    memset(pv_n_runcalc, 0, sizeof pv_n_runcalc);
    memset(pv_n_runlen, 0, sizeof pv_n_runlen);
    memset(pv_t_cat, 0, sizeof pv_t_cat);
    memset(pv_t_runcalc, 0, sizeof pv_t_runcalc);
    memset(pv_t_ecat, 0, sizeof pv_t_ecat);
    memset(pv_n_ecat, 0, sizeof pv_n_ecat);
    picosid::sp_t_clock3 = picosid::sp_t_after3 = picosid::sp_t_one = picosid::sp_t_write = 0;
    picosid::sp_n_clock3 = picosid::sp_n_one = picosid::sp_n_write = 0;
    picosid::sp_t_frame = picosid::sp_n_frame = 0;
#endif
    const uint32_t t0 = now();
    // packed, as the PIO sends them: the same decoding as on the bus
    picosid::feedDumpPacked(core0, picosid::benchDump, picosid::benchDumpCount);
    testCpuCycles = now() - t0;     // < 14 s at 300 MHz (the DWT counter wraps then)
    uint64_t cycles = 1;
    for (size_t i = 0; i < picosid::benchDumpCount; i++)
        cycles += picosid::benchDump[i].delta;
    testCycles = cycles;
    testWaitCycles = ringWaitCycles;
    sink.marker(picosid::RK_TEST_END);
    sink.lossy = true;
    // the profile in use again (the bus restarts with fresh voices, as after a reset)
    core0.init(&sink, builtOsc, builtEnv, (*waves)[0], pulldowns, rateDiv(), !active8580);
    core0.regs = &sidRegs;
    core0.pv.approx = approxForce;
#endif
}

// Core 0's whole life after the boot: interrupts off, never returns. Each pass takes one
// packed bus word from the bus ring (the DMA fills it from the PIO) and hands it to the
// pipe (core0.packed: the writes, the voices, the frames for core 1). Around that, only
// what can't wait or is cheap:
// - a profile switch's new voice tables, copied in small steps between bus words (the
//   PIO's FIFO holds only 8 words; the ring gives slack, but not for a whole table);
// - the overload rule, from how far the DMA is ahead (OVERLOAD_ON / OVERLOAD_OFF);
// - every 1024 words: the watchdog's heartbeat, the firmware update's latest answer onto
//   $D41D-$D41F (fwPoll), a self-test request and the PIO's stall flag (all but the last
//   also while waiting for the bus);
// - /RES held low: the voices reset once, the words dropped until it rises;
// - the access log (key 'w'), only while it is on.
// It runs from RAM and checks no more than this per word: at ~32 words per 1000 SID cycles
// on an idle bus but a word every 7-24 cycles in a write burst, the loop itself must stay
// cheap next to the voices.
void __not_in_flash_func(core0Loop)()
{
    save_and_disable_interrupts();
    const uint32_t stallBit = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm);
    bool inReset = false;
    bool refreshing = false;
    uint32_t words = 0;
    bool waiting = false;
    uint32_t waitStart = 0;
    uint32_t rd = busRingWritePos(), wr = rd;   // core 0's read position, the DMA's
    uint32_t logCycles = 0;
    for (;;)
    {
        if (pulldownsDropRequest && !pulldownsDropped)
        {
            core0.dropPulldowns();      // a profile build takes their memory
            __dmb();
            pulldownsDropped = true;
        }
        if (tablesChanged)
        {
            // a profile switch: the new voice tables, 256 entries per pass (~10 us: the
            // PIO FIFO holds 8 words)
            __dmb();
            if (refreshing == false)
            {
                core0.beginTables(builtOsc, builtEnv, pulldowns, !active8580);
                sidRegs.setModel(!active8580);
                refreshing = true;
            }
            if (core0.refreshTables(256))
            {
                refreshing = false;
                __dmb();
                tablesChanged = false;
            }
        }
        if (rd == wr)
        {
            wr = busRingWritePos();
            if (rd == wr)
            {
                if (!waiting)
                {
                    waiting = true;
                    waitStart = now();
                }
                core0Beat++;
                fwPoll();
                if (testRequest)
                {
                    selfTest();
                    testRequest = false;
                    rd = wr = busRingWritePos();    // the bus words meanwhile: dropped
                }
                continue;
            }
            if (waiting)
            {
                core0IdleCycles += now() - waitStart;
                waiting = false;
            }
            const uint32_t lag = (wr - rd) & BUS_RING_MASK;
            if (lag > busLagMax)
                busLagMax = lag;
            if (lag > OVERLOAD_ON && !core0.pv.approx)
            {
                core0.pv.approx = 1;
                overloads++;
            }
            else if (lag < OVERLOAD_OFF && !approxForce)
                core0.pv.approx = 0;
        }
        const uint32_t w = busRing[rd];
        rd = (rd + 1) & BUS_RING_MASK;
        if ((++words & 0x3ff) == 0)
        {
            busWords = words;
            core0Beat++;
            fwPoll();
            if (testRequest)    // also when words keep coming (a floating Φ2 on the desk)
            {
                selfTest();
                testRequest = false;
                rd = wr = busRingWritePos();
                continue;
            }
            if (pio->fdebug & stallBit)
            {
                pio->fdebug = stallBit;
                pioStalls++;
            }
        }
        const bool res = !(w & (1u << PIN_RES));
        if (res)
        {
            if (!inReset)
            {
                core0.reset();
                audioMuted = 0;
                if (fwMode)
                    fwResetSeen = true;
            }
            inReset = true;
            continue;
        }
        inReset = false;
        if (accessLog)
        {
            const uint32_t x = w >> picosid::PACK_SHIFT;
            if (x == picosid::PACK_IDLE32)
                logCycles += 32;
            else
            {
                logCycles += 31 - x + 1;    // the idle cycles and the access's own
                const uint32_t n = accessLogCount;
                if (!accessLogStop)
                {
                    const uint32_t i = n & (ACCESS_LOG_SIZE - 1);
                    accessLog[2 * i] = logCycles;
                    accessLog[2 * i + 1] = w & picosid::PACK_PINS;
                    __dmb();
                    accessLogCount = n + 1;
                }
                logCycles = 0;
            }
        }
        core0.packed(w);
    }
}

// ---------------------------------------------------------------- core 1

bool justFlashed;       // this is the first boot after a UF2 copy

// The output's soft limiter, for one side of the average: x is the distance from the average
// (>= 0), room the distance to the end of the PWM's range on that side. Up to the knee (3/4
// of the room, less a small margin) x passes unchanged; past it the curve bends smoothly
// (slope 1 at the knee) towards the limit, so the loudest peaks are rounded off, not cut flat.
static inline int32_t softLimit(int32_t x, int32_t room)
{
    const int32_t limit = room - 256;
    if (limit <= 0)
        return x < room ? x : room;
    const int32_t knee = limit - (limit >> 2);
    if (x <= knee)
        return x;
    const int32_t over = x - knee, span = limit - knee;     // over / (1 + over / span)
    return knee + static_cast<int32_t>(int64_t(over) * span / (over + span));
}

// ---- the firmware update, core 1's part (see fwMode) ----

// Where the image goes: the other slot of the boot ROM's A/B pair (the partition table,
// docs/firmware-update.md). Nothing in our own slot is touched.
static_assert(sizeof(fw_update) + FW_FRAME_MAX + 8 <= sizeof(BuiltBlock),
              "the update's buffers don't fit in the profile's tables");

// the flash operations (from RAM, interrupts off: as the settings log's)
int fwErase(void*, uint32_t offset)
{
    FlashGuard guard;
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    return 0;
}

int fwProgram(void*, uint32_t offset, const uint8_t* data)
{
    FlashGuard guard;
    flash_range_program(offset, data, FLASH_SECTOR_SIZE);
    return 0;
}

void fwRead(void*, uint32_t offset, uint8_t* data, uint32_t n)
{
    std::memcpy(data, reinterpret_cast<const void*>(FLASH_RAW + offset), n);
}

// Partition p's flash range [start, end) from the boot ROM's table; false if there's none
bool partitionRange(int p, uint32_t& start, uint32_t& end)
{
    if (p < 0)
        return false;
    constexpr uint32_t want = PT_INFO_PARTITION_LOCATION_AND_FLAGS | PT_INFO_SINGLE_PARTITION;
    uint32_t info[3];
    const int words = rom_get_partition_table_info(info, 3, want | (uint32_t(p) << 24));
    if (words != 3 || info[0] != (PT_INFO_PARTITION_LOCATION_AND_FLAGS | PT_INFO_SINGLE_PARTITION))
        return false;
    const uint32_t first = (info[1] & PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_BITS) >>
                           PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_LSB;
    const uint32_t last = (info[1] & PICOBIN_PARTITION_LOCATION_LAST_SECTOR_BITS) >>
                          PICOBIN_PARTITION_LOCATION_LAST_SECTOR_LSB;
    start = first * FLASH_SECTOR_SIZE;
    end = (last + 1) * FLASH_SECTOR_SIZE;
    return end > start;
}

// The other slot of p's A/B pair, or -1
int otherSlot(int p)
{
    if (p < 0)
        return -1;
    const int b = rom_get_b_partition(uint(p));     // p is an A: its B
    if (b >= 0)
        return b;
    for (int a = 0; a < 16; a++)                    // p is a B: the A that has it
        if (a != p && rom_get_b_partition(uint(a)) == p)
            return a;
    return -1;
}

// The slot an update goes to: [start, end), checked against our own slot and the settings;
// false if there's none
bool updateSlot(uint32_t& start, uint32_t& end)
{
    uint32_t ownStart, ownEnd;
    if (!partitionRange(bootPartition, ownStart, ownEnd) ||
        !partitionRange(otherSlot(bootPartition), start, end))
        return false;
    return end <= SETTINGS_OFFSET && (end <= ownStart || start >= ownEnd);
}

void fwAnswer(uint8_t number, uint8_t status)
{
    fwAnswerNumber = number;
    fwAnswerStatus = status;
    __dmb();
    fwAnswerSeq = fwAnswerSeq + 1;
}

// A reboot. slot: a flash update boot into the slot that starts there (the new image,
// on trial); 0: a plain reboot (the boot ROM picks: never an image still on trial).
[[noreturn]] void fwReboot(const char* why, uint32_t slot = 0)
{
    printf("# %s: rebooting%s\n", why, slot ? " into the new image (on trial)" : "");
    const absolute_time_t until = make_timeout_time_ms(100);    // the line out over USB
    while (absolute_time_diff_us(get_absolute_time(), until) > 0)
    {
        tud_task();
        textPump();
    }
    if (slot)
        rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, 10,
                   XIP_BASE + slot, 0);
    watchdog_reboot(0, 0, 0);       // a plain reboot (not the hang's BOOTSEL)
    for (;;)
        tight_loop_contents();
}

// The other slot unbootable: its first sector erased (the boot ROM looks for an image only
// in a slot's first 4 KB), unless it is erased already. Returns what it found.
const char* eraseOtherSlot()
{
    uint32_t start, end;
    if (!partitionRange(otherSlot(bootPartition), start, end))
        return "no other slot";
    const uint8_t* p = reinterpret_cast<const uint8_t*>(FLASH_RAW + start);
    for (uint32_t i = 0; i < FLASH_SECTOR_SIZE; i++)
        if (p[i] != 0xff)
        {
            fwErase(nullptr, start);
            return "erased now";
        }
    return "erased already";
}

// Console 'F' (a test): the update's flash work without an update, for `seconds`: rounds
// of four sector erases, writes and read-backs (an update's heaviest frame, D 7) in the
// free sector between the slots and the settings, ~40 ms apart. The sound stops meanwhile
// (core 1). For the C64 crash during updates: a C64 polling the registers meanwhile.
// A test SM that watches Φ2 for short phases: each high or low phase shorter than ~210 ns
// (64 cycles; a real one is ~490 ns) pushes a word: 0 = a short high, ~0 = a short low.
struct GlitchWatch
{
    PIO pio = nullptr;
    int sm = -1;
    uint offset = 0;
    uint8_t length = 0;
    uint32_t shortHigh = 0, shortLow = 0;

    bool start()
    {
        uint16_t prog[15];
        int i = 0;
        const uint top = 0, hi = 2, hic = 4, lo = 7, shortHi = 10, shortLo = 12;
        prog[i++] = (uint16_t)pio_encode_wait_gpio(true, PIN_PHI2);          // 0 top
        prog[i++] = (uint16_t)pio_encode_set(pio_x, 15);                      // 1
        prog[i++] = (uint16_t)pio_encode_jmp_pin(hic);                        // 2 hi
        prog[i++] = (uint16_t)pio_encode_jmp(shortHi);                        // 3
        prog[i++] = (uint16_t)(pio_encode_jmp_x_dec(hi) | pio_encode_delay(2)); // 4 hic
        prog[i++] = (uint16_t)pio_encode_wait_gpio(false, PIN_PHI2);         // 5
        prog[i++] = (uint16_t)pio_encode_set(pio_x, 15);                      // 6
        prog[i++] = (uint16_t)pio_encode_jmp_pin(shortLo);                    // 7 lo
        prog[i++] = (uint16_t)(pio_encode_jmp_x_dec(lo) | pio_encode_delay(2)); // 8
        prog[i++] = (uint16_t)pio_encode_jmp(top);                            // 9
        prog[i++] = (uint16_t)pio_encode_push(false, false);                  // 10 shortHi
        prog[i++] = (uint16_t)pio_encode_jmp(top);                            // 11
        prog[i++] = (uint16_t)pio_encode_mov_not(pio_isr, pio_null);         // 12 shortLo
        prog[i++] = (uint16_t)pio_encode_push(false, false);                  // 13
        prog[i++] = (uint16_t)pio_encode_jmp(top);                            // 14
        pio_program_t program = {};
        program.instructions = prog;
        program.length = (uint8_t)i;
        program.origin = -1;
        for (PIO p : { pio0, pio1, pio2 })
            if (pio_can_add_program(p, &program))
            {
                sm = pio_claim_unused_sm(p, false);
                if (sm < 0)
                    continue;
                pio = p;
                offset = pio_add_program(p, &program);
                length = program.length;
                break;
            }
        if (!pio)
            return false;
        pio_sm_config c = pio_get_default_sm_config();
        sm_config_set_wrap(&c, offset, offset + program.length - 1);
        sm_config_set_jmp_pin(&c, PIN_PHI2);
        sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
        pio_sm_init(pio, (uint)sm, offset, &c);
        pio_sm_set_enabled(pio, (uint)sm, true);
        return true;
    }
    void drain()
    {
        while (!pio_sm_is_rx_fifo_empty(pio, (uint)sm))
            (pio_sm_get(pio, (uint)sm) ? shortLow : shortHigh)++;
    }
};

constexpr uint32_t CHURN_SECTOR = 0x1fc000;
static_assert(CHURN_SECTOR + FLASH_SECTOR_SIZE <= SETTINGS_OFFSET, "the churn hits the settings");
// mode: 'F' all, 'G' none (core 1's interrupts off as long), 'E' erase only, 'W' write only,
// 'R' the read-back only
void flashChurn(uint32_t seconds, char mode = 'F')
{
    const bool noFlash = mode == 'G';
    uint8_t* data = static_cast<uint8_t*>(std::malloc(2 * FLASH_SECTOR_SIZE));
    if (!data)
    {
        printf("# flash churn: no memory\n");
        return;
    }
    uint8_t* check = data + FLASH_SECTOR_SIZE;
    uint32_t rounds = 0, bad = 0;
    GlitchWatch glitch;
    if (!glitch.start())
        printf("# flash churn: no room for the PHI2 watch\n");
    // a second without flash work first: the baseline
    uint32_t baseHigh = 0, baseLow = 0;
    if (glitch.pio)
    {
        const absolute_time_t base = make_timeout_time_ms(1000);
        while (absolute_time_diff_us(get_absolute_time(), base) > 0)
            glitch.drain();
        baseHigh = glitch.shortHigh;
        baseLow = glitch.shortLow;
        glitch.shortHigh = glitch.shortLow = 0;
    }
    const absolute_time_t until = make_timeout_time_ms(seconds * 1000);
    printf("# flash churn: %lu s at %06lx\n", (unsigned long)seconds, (unsigned long)CHURN_SECTOR);
    while (absolute_time_diff_us(get_absolute_time(), until) > 0)
    {
        for (int s = 0; s < 4; s++)
        {
            for (uint32_t i = 0; i < FLASH_SECTOR_SIZE; i++)
                data[i] = uint8_t(i * 7 + rounds * 13 + s);
            if (noFlash)
            {
                // 'G': the same time with core 1's interrupts off, but no flash
                const uint32_t irq = save_and_disable_interrupts();
                busy_wait_us_32(45000);
                restore_interrupts(irq);
                continue;
            }
            if (mode == 'F' || mode == 'E')
                fwErase(nullptr, CHURN_SECTOR);
            if (glitch.pio)
                glitch.drain();
            if (mode == 'F' || mode == 'W')
                fwProgram(nullptr, CHURN_SECTOR, data);
            if (glitch.pio)
                glitch.drain();
            if (mode == 'R')
                for (int k = 0; k < 40; k++)    // ~as long as an erase
                    fwRead(nullptr, CHURN_SECTOR, check, FLASH_SECTOR_SIZE);
            if (mode == 'F' || mode == 'R')
                fwRead(nullptr, CHURN_SECTOR, check, FLASH_SECTOR_SIZE);
            if (mode == 'F' && std::memcmp(data, check, FLASH_SECTOR_SIZE) != 0)
                bad++;
        }
        rounds++;
        watchdog_update();
        const absolute_time_t pause = make_timeout_time_ms(40);
        while (absolute_time_diff_us(get_absolute_time(), pause) > 0)
        {
            tud_task();
            textPump();
            if (glitch.pio)
                glitch.drain();
        }
    }
    fwErase(nullptr, CHURN_SECTOR);
    std::free(data);
    if (glitch.pio)
    {
        glitch.drain();
        pio_sm_set_enabled(glitch.pio, (uint)glitch.sm, false);
        pio_sm_unclaim(glitch.pio, (uint)glitch.sm);
        pio_program_t used = {};
        used.length = glitch.length;
        used.origin = -1;
        pio_remove_program(glitch.pio, &used, glitch.offset);
        printf("# flash churn: short PHI2 phases (at least; the FIFO holds 8): baseline 1 s high %lu "
               "low %lu; during the churn high %lu low %lu\n", (unsigned long)baseHigh,
               (unsigned long)baseLow, (unsigned long)glitch.shortHigh,
               (unsigned long)glitch.shortLow);
    }
    printf("# flash churn: %lu rounds (%lu sectors), %lu read back wrong\n", (unsigned long)rounds,
           (unsigned long)(rounds * 4), (unsigned long)bad);
}

// Command $0F: keep the firmware on trial. The boot ROM's explicit buy clears the image's
// try-before-you-buy flag (4 KB of work space, from the heap) and the old slot becomes
// unbootable: its first sector is erased (here, if the boot ROM didn't), so this slot is
// the one that boots from now on. Answers FW_ANSWER, $0F, the status: DONE, NOT_TRIAL (no
// partition table: NO_SLOTS), FLASH (the buy failed).
void runConfirm()
{
    fwConfirm = false;
    uint8_t st;
    if (bootPartition < 0)
        st = FW_ST_NO_SLOTS;
    else if (!onTrial)
        st = FW_ST_NOT_TRIAL;
    else
    {
        st = FW_ST_FLASH;
        void* work = std::malloc(4096);             // word-aligned (malloc: 8)
        int rc = -1;
        if (work)
        {
            const auto buy = reinterpret_cast<rom_explicit_buy_fn>(
                rom_func_lookup(ROM_FUNC_EXPLICIT_BUY));
            {
                FlashGuard guard;               // all our code is in RAM
                rc = buy(static_cast<uint8_t*>(work), 4096);
            }
            std::free(work);
            mapRawFlash();          // (in case the boot ROM's flash code reset the windows)
        }
        if (rc == 0)
        {
            onTrial = false;
            st = FW_ST_DONE;
            printf("# confirmed: slot %d stays; the old slot's first sector: %s\n",
                   bootPartition, eraseOtherSlot());
        }
        else
            printf("# confirm: the boot ROM's buy failed (%d)\n", rc);
    }
#if PICOSID_BOOTSEL_FALLBACK
    watchdog_enable(2000, true);    // the buy turns the watchdog off
#endif
    fwAnswer(SC_CMD_CONFIRM, st);
}

// Update mode: never returns. level: the PWM level the output holds (silence).
[[noreturn]] void runUpdate(uint16_t level)
{
    for (uint16_t& x : audioRing)
        x = level;
    // the profile's tables aren't used from here on (the filter stopped; core 0's voices
    // don't read them): the update's buffers go there
    fw_update* u = reinterpret_cast<fw_update*>(&built);
    const fw_flash ops{ nullptr, fwErase, fwProgram, fwRead };
    fwRx.buf = reinterpret_cast<uint8_t*>(&built) + ((sizeof(fw_update) + 7) & ~size_t(7));
    // refused (no slot to write, or on trial: the old slot is the only good image then):
    // every frame gets that answer, until the C64 sends 'R'
    uint32_t slotStart = 0, slotEnd = 0;
    uint8_t refused = 0;
    if (!updateSlot(slotStart, slotEnd))
        refused = FW_ST_NO_SLOTS;
    else if (onTrial)
        refused = FW_ST_TRIAL;
    else
        fw_update_init(u, &ops, slotStart, slotEnd);
    if (refused)
        printf("# update mode refused: %s\n", refused == FW_ST_NO_SLOTS ?
               "no partition table (install it over USB once)" : "this firmware is on trial");
    else
        printf("# update mode: the sound is off; the image goes to slot %d, flash %06lx-%06lx\n",
               otherSlot(bootPartition), (unsigned long)slotStart, (unsigned long)slotEnd);
    __dmb();
    fwRx.state = FW_RX_IDLE;
    fwAnswer(0, refused ? refused : FW_ST_READY);
    uint32_t lastBeat = core0Beat;
    absolute_time_t beatSeen = get_absolute_time(), lastFrame = beatSeen;
    for (;;)
    {
        // the watchdog: fed while core 0 lives (it collects the frames)
        const absolute_time_t t = get_absolute_time();
        if (core0Beat != lastBeat)
        {
            lastBeat = core0Beat;
            beatSeen = t;
        }
        if (absolute_time_diff_us(beatSeen, t) < 1000000)
            watchdog_update();
        tud_task();
        textPump();
        if (fwResetSeen)
            fwReboot("update: the C64 was reset");
        if (absolute_time_diff_us(lastFrame, t) > 60000000)
            fwReboot("update: no frame for 60 s");
        if (fwRx.state != FW_RX_FULL)
            continue;
        __dmb();
        const uint8_t kind = fwRx.kind, number = fwRx.buf[0];
        const uint32_t length = fw_frame_length(&fwRx);
        if (kind == FW_KIND_REBOOT && fw_frame_check(kind, fwRx.buf, length))
        {
            fwAnswer(number, FW_ST_OK);
            fw_rx_release(&fwRx);
            // the image complete and checked: into it, on trial
            const bool done = !refused && u->ended && u->endStatus == FW_ST_DONE;
            fwReboot("update: the C64 asked", done ? slotStart : 0);
        }
        const uint32_t t0 = time_us_32();
        const int st = refused ? refused : fw_update_frame(u, kind, fwRx.buf, length);
        fwAnswer(number, uint8_t(st));
        fw_rx_release(&fwRx);
        lastFrame = get_absolute_time();
        printf("# update: frame %c %u (%lu bytes): %02x in %lu ms; %lu bytes out, %lu in the flash\n",
               kind >= 32 && kind < 127 ? kind : '?', unsigned(number), (unsigned long)length,
               unsigned(st), (unsigned long)((time_us_32() - t0) / 1000), (unsigned long)u->out,
               (unsigned long)u->written);
        if (st == FW_ST_DONE)
            printf("# update: the image is in the flash at %06lx, %lu bytes, CRC-32 %08lx: checked\n",
                   (unsigned long)slotStart, (unsigned long)u->header.rawLength,
                   (unsigned long)u->header.rawCrc);
    }
}

void core1Main()
{
    // USB on this core: main() started it on core 0 (stdio_usb_init works only on the core
    // of the default alarm pool) and left its interrupt off there. It is enabled here, and
    // tud_task() runs in this loop (the SDK's background task is off: it would need core 0's
    // timer). All printing is on this core, so TinyUSB's own interrupt toggles stay here.
    irq_set_enabled(USBCTRL_IRQ, true);
    fakeStart();
    reg32(0xE000EDFC) |= 1u << 24;     // this core's DWT cycle counter too (now())
    reg32(0xE0001000) |= 1u;
    const absolute_time_t core1Start = get_absolute_time();     // after the profile's build

    gpio_set_function(PIN_AUDIO, GPIO_FUNC_PWM);
    const uint slice = pwm_gpio_to_slice_num(PIN_AUDIO);
    pwm_config pc = pwm_get_default_config();
    pwm_config_set_clkdiv(&pc, 1.f);
    PWM_WRAP = SYS_KHZ * 1000u / 985248u * rateDiv() - 1;   // one PWM period per filter step
    pwm_config_set_wrap(&pc, PWM_WRAP);
    // silence (mid level) in the ring, then the DMA: 16-bit writes to the compare register
    // set both channels (only A's pin is the PWM's), the read side wraps on the ring
    for (uint16_t& x : audioRing)
        x = static_cast<uint16_t>((PWM_WRAP + 1) / 2);
    audioDma = dma_claim_unused_channel(true);
    {
        dma_channel_config dc = dma_channel_get_default_config(audioDma);
        channel_config_set_transfer_data_size(&dc, DMA_SIZE_16);
        channel_config_set_read_increment(&dc, true);
        channel_config_set_write_increment(&dc, false);
        channel_config_set_ring(&dc, false, 13);        // 8192 bytes: the ring
        channel_config_set_dreq(&dc, pwm_get_dreq(slice));
        dma_channel_configure(audioDma, &dc, &pwm_hw->slice[slice].cc, audioRing,
                              dma_encode_endless_transfer_count(), true);
        audioDmaOn = true;
    }
    pwm_init(slice, &pc, true);
    uint32_t audioWrite = AUDIO_TARGET;     // the next level's index (counts on)
    uint32_t audioResyncs = 0, audioTop = PWM_WRAP;
    uint16_t audioLast = static_cast<uint16_t>((PWM_WRAP + 1) / 2);
    // the mute (audioMuted): the output fades to its own average (no DC step, so no click)
    // over 1024 frames (~4 ms), and back. The average follows the output slowly (4096 frames).
    int32_t audioGain = 1024;           // 0-1024
    int32_t audioDc = 32768 << 8;       // the output's average, x256
    constexpr int32_t OUT_GAIN = 2;     // the output gain around that average (see the frames)
    uint8_t shownMuted = 0;             // printed on the console
    // the PWM period in 1/65536 CPU cycles (TOP + 1): measured from the frames each second
    uint32_t audioPeriod = (PWM_WRAP + 1) << 16, audioDither = 0;
    bool audioLocked = false;           // audioPeriod measured at least once
    uint32_t audioMisses = 0;           // seconds in a row far from audioPeriod
    int32_t audioFillAvg = int32_t(AUDIO_TARGET) << 8;     // the ring's fill, smoothed (x256)
    uint32_t audioFillMin = AUDIO_RING_SIZE;                // the lowest fill this second
    auto audioRead = [] {
        return static_cast<uint32_t>((dma_hw->ch[audioDma].read_addr -
                                      reinterpret_cast<uintptr_t>(audioRing)) >> 1);
    };

    // the filter: a 6581's or an 8580's, the active profile's chip (use8580)
    const pf6581_params* params = &built.p6;
    const pf8580_params* params8 = &built.p8;
    static pf6581 f;
    static pf8580 f8;
    bool use8580 = false;
    // $D415-$D418 as written: put back after the filter is set up anew (a profile switch,
    // the self-test)
    uint8_t filterRegs[4] = {};
    auto writeFilter = [&](int reg, uint8_t v) {
        if (use8580)
            pf8580_write(&f8, reg, v);
        else
            pf6581_write_fpu(&f, reg, v);
        filterRegs[reg - 0x15] = v;
    };
    auto initFilter = [&] {
        if (use8580)
            pf8580_init(&f8, params8);
        else
            pf6581_init_fpu(&f, params);
    };
    // the envelope DAC: applied per frame
    auto restart = [&](const pf6581_params* p, const float* env) {
        use8580 = false;
        params = p;
        pf6581_init_fpu(&f, params);
        pf6581_set_env_dac_fpu(&f, env);
        for (int r = 0; r < 4; r++)
            pf6581_write_fpu(&f, 0x15 + r, filterRegs[r]);
    };
    auto restart8580 = [&](const pf8580_params* p, const float* env) {
        use8580 = true;
        params8 = p;
        pf8580_init(&f8, params8);
        pf8580_set_env_dac(&f8, env);
        for (int r = 0; r < 4; r++)
            pf8580_write(&f8, 0x15 + r, filterRegs[r]);
    };
    // the active profile's
    auto restartActive = [&] {
        if (active8580)
            restart8580(&built.p8, builtEnv);
        else
            restart(&built.p6, builtEnv);
    };
    restartActive();
    // a switch while running: the filter stops for the build (core 0 goes on, the ring drops
    // frames and resyncs afterwards). The pulldowns are refilled in place (static, no
    // allocation) at the build's end; core 0 then takes the new voice DACs and the model.
    // The audio is muted meanwhile: the DMA keeps playing the ring in a loop, so the whole
    // ring holds the last level (a steady level is silence past the output capacitor; the
    // last ~4 ms of sound would otherwise repeat as a buzz for the build's ~1.2 s). After
    // the build the ring is half full again from the DMA's position, as after an underrun.
    auto switchProfile = [&](int profile) {
        for (uint16_t& x : audioRing)
            x = audioLast;
        // A 6581 build takes ~43 KB of heap (residfp's SID and its filter config). With the
        // 40 KB pulldown table held there were ~40 KB left after an 8580 boot: the build ran
        // out and hung (to BOOTSEL). Core 0 lets go of the table for the build (combined
        // waveforms play plain meanwhile; the sound is muted anyway), and fillPulldownsFor
        // takes it again at the build's end. Without core 0's answer (busy in a self-test)
        // the table stays, as before.
        if (pulldowns)
        {
            fakePulldowns = nullptr;    // the OSC3 fake (this core's interrupt) too
            pulldownsDropped = false;
            __dmb();
            pulldownsDropRequest = true;
            const uint32_t t0 = time_us_32();
            while (!pulldownsDropped && time_us_32() - t0 < 100000u)
                tight_loop_contents();
            pulldownsDropRequest = false;
            if (pulldownsDropped)
            {
                std::free(pulldowns);
                pulldowns = nullptr;
                pulldownKind = -1;
            }
            else
                fakePulldowns = pulldowns;
        }
#if PICOSID_HEAP_TRACE
        {
            const struct mallinfo m = mallinfo();
            printf("# switch to %d: arena %lu, in use %lu, free %lu, sbrk room %lu\n", profile,
                   (unsigned long)m.arena, (unsigned long)m.uordblks, (unsigned long)m.fordblks,
                   (unsigned long)(reinterpret_cast<uintptr_t>(&__HeapLimit) - reinterpret_cast<uintptr_t>(&__end__) - m.arena));
            tracePump();
        }
#endif
        buildFeeds = true;      // the watchdog and USB go on during the build
        buildProfile(profile);
        buildFeeds = false;
        {
            const uint32_t read = audioRead();
            for (uint32_t i = 0; i < AUDIO_TARGET; i++)
                audioRing[(read + 8 + i) & (AUDIO_RING_SIZE - 1)] = audioLast;
            audioWrite = read + 8 + AUDIO_TARGET;
            audioFillAvg = int32_t(AUDIO_TARGET) << 8;
        }
        restartActive();
        __dmb();
        tablesChanged = true;
        printProfile();
    };

    // key 'o': the next OUT_LOG_SIZE filter outputs, and the CPU cycle count at every 64th
    constexpr uint32_t OUT_LOG_SIZE = 16384;
    uint16_t* outLog = nullptr;
    uint32_t* outLogTime = nullptr;     // with outLog (not on this core's 8 KB stack)
    uint32_t outLogCount = 0;
    uint32_t outLogPrinted = 0;         // the lines sent so far (64 outputs each)
    uint32_t tail = 0;
    bool testing = false;
    bool testedThisSecond = false;      // no PWM period measured from such a second
    uint32_t stepHash = 2166136261u;
    uint64_t steps = 0;
    uint32_t frames = 0, lastFrames = 0;
    absolute_time_t nextStatus = make_timeout_time_ms(1000);
#if PICOSID_BOOTSEL_FALLBACK
    absolute_time_t nextBeatCheck = make_timeout_time_ms(100);
    uint32_t lastBeat = 0;
    core1StartMs = to_ms_since_boot(get_absolute_time());
    watchdog_enable(2000, true);    // 2 s; paused while a debugger halts the cores
#endif
    uint32_t lastStalls = 0, lastWaits = 0, lastDropped = 0;
    uint32_t lastIdle = 0, lastStatusT = 0;
    uint32_t resyncs = 0;
    uint32_t seenCount[8] = {};
    uint32_t outMin = 65535, outMax = 0;    // the filter output's range since the last stats line
    bool usbSeen = false;
    potSetModes(cfg.s.potMode, cfg.s.potTrim);  // the saved ones (cfg is set before the cores start)
    potPioStart();                      // the paddles, from power-on (quiet: 'm' prints)
    for (;;)
    {
        // at most 256 entries (~0.8 ms of sound), then USB and the watchdog get their turn
        for (int n = 0; n < 256 && tail != shared.head; n++)
        {
            __dmb();
            const picosid::RingEntry e = shared.ring[tail % RING_SIZE];
            shared.tail = ++tail;
            switch (e.kind)
            {
            case picosid::RK_FRAME:
            {
                const uint16_t out = use8580 ? pf8580_clock_sum(&f8, e.v, e.b)
                                             : pf6581_clock_sum_fpu(&f, e.v, e.b);
                if (outLog && outLogCount < OUT_LOG_SIZE)
                {
                    if ((outLogCount & 63) == 0)
                        outLogTime[outLogCount >> 6] = now();
                    outLog[outLogCount++] = out;
                }
                if (!testing)       // the self-test runs faster than the PWM
                {
                    const int32_t gainTo = audioMuted ? 0 : 1024;
                    if (audioGain != gainTo)
                        audioGain += audioGain < gainTo ? 1 : -1;
                    audioDc += ((int32_t(out) << 8) - audioDc) >> 12;
                    if (out < outMin) outMin = out;
                    if (out > outMax) outMax = out;
                    // the output gain (x2, +6 dB) and the mute fade, around the output's average
                    // so the level stays centred, then the soft limiter for the peaks that x2
                    // takes past the PWM's range (Fortress of Narzod on an 8580 profile reaches
                    // 52000-63000 around ~30000 before the gain); the clamp is the last guard,
                    // so a level never wraps. A real 8580 is still ~7.5 dB louder
                    const int32_t dc = audioDc >> 8;
                    int32_t d = ((int32_t(out) - dc) * audioGain * OUT_GAIN) >> 10;
                    d = d >= 0 ? softLimit(d, 65535 - dc) : -softLimit(-d, dc);
                    int32_t level = dc + d;
                    level = level < 0 ? 0 : (level > 65535 ? 65535 : level);
                    audioLast = static_cast<uint16_t>((static_cast<uint32_t>(level) * (PWM_WRAP + 1)) >> 16);
                    // the fill just before this level: right after a stall, its lowest
                    const uint32_t fillNow = (audioWrite - audioRead()) & (AUDIO_RING_SIZE - 1);
                    if (fillNow < audioFillMin)
                        audioFillMin = fillNow;
                    audioRing[audioWrite++ & (AUDIO_RING_SIZE - 1)] = audioLast;
                }
                frames++;
                if (testing)
                {
                    uint32_t x = out;
                    for (int i = 0; i < 4; i++)
                    {
                        stepHash = (stepHash ^ (x & 0xff)) * 16777619u;
                        x >>= 8;
                    }
                    steps++;
                }
                break;
            }
            case picosid::RK_WRITE:
                writeFilter(e.b[0], e.b[1]);
                break;
            case picosid::RK_RESET:
                initFilter();
                filterRegs[0] = filterRegs[1] = filterRegs[2] = filterRegs[3] = 0;
                break;
            case picosid::RK_RESYNC:
                // core 0 dropped entries: the filter registers as they are now
                if (e.v[0] & 1)
                    initFilter();
                writeFilter(0x15, e.b[0]);
                writeFilter(0x16, e.b[1]);
                writeFilter(0x17, e.b[2]);
                writeFilter(0x18, static_cast<uint8_t>(e.v[1]));
                resyncs++;
                break;
            case picosid::RK_TEST_START:
                // the reference profile, fresh (as the PC's run): the board's own build of
                // it when that's the profile in use (what plays, from RAM), else the PC's
                // (in flash: the speed line then includes flash waits)
                filterRegs[0] = filterRegs[1] = filterRegs[2] = filterRegs[3] = 0;
                if (test8580)
                    restart8580(&built.p8, builtEnv);       // the active 8580 profile
                else if (activeProfile == referenceProfile)
                    restart(&built.p6, builtEnv);
#if !PICOSID_LEAN
                else
                {
                    printf("# self-test: on the PC's profile %d from flash (profile %d is in use)\n",
                           referenceProfile, activeProfile);
                    restart(reference(), pfEnvDAC);
                }
#endif
                stepHash = 2166136261u;
                steps = 0;
                testing = true;
                break;
            case picosid::RK_TEST_END:
            {
                testing = false;
                testedThisSecond = true;
                filterRegs[0] = filterRegs[1] = filterRegs[2] = filterRegs[3] = 0;
                restartActive();
                const double secs = double(testCpuCycles) / clock_get_hz(clk_sys);
                // the expected steps and hash: the 6581 reference's, or the 8580 profile's
                uint32_t wantSteps = static_cast<uint32_t>(PIPE_STEPS), wantHash = PIPE_STEP_HASH;
                if (test8580)
                {
                    wantSteps = 0;
                    wantHash = 0;
                    for (const auto& x : pipe8580Expected)
                        if (std::strcmp(x.name, pf_profile_name(activeProfile)) == 0)
                        {
                            wantSteps = x.steps;
                            wantHash = x.hash;
                        }
                }
                // no %llu: the SDK's printf misread the arguments after one (a fault on %s)
                printf("# self-test (%s): %lu SID cycles, %lu filter steps (host %lu), step hash "
                       "%08lx (host %08lx): %s\n", test8580 ? "8580" : "6581",
                       (unsigned long)testCycles, (unsigned long)steps,
                       (unsigned long)wantSteps, (unsigned long)stepHash,
                       (unsigned long)wantHash,
                       (steps == wantSteps && stepHash == wantHash) ? "MATCH" : "DIFFER");
                printf("# speed: %.0f SID cycles/s (a PAL C64: 985248, so %.0f%%); core 0 busy "
                       "%.1f CPU cycles per SID cycle (budget %.0f)\n",
                       testCycles / secs, 100.0 * 985248.0 / (testCycles / secs),
                       double(testCpuCycles - testWaitCycles) / double(testCycles),
                       clock_get_hz(clk_sys) / 985248.0);
#ifdef PV_TIMING
                {
                    const double c = double(testCycles);
                    printf("# timing per SID cycle: pv_clock3 %.1f (setup %.1f, oscillators %.1f, "
                           "envelopes %.1f), after it %.1f; single cycles %.1f (%lu of them, %.0f "
                           "each); writes %.1f (%lu, %.0f each); ring waits %.1f; frames %.1f (%.0f each)\n",
                           picosid::sp_t_clock3 / c, pv_t_pre / c, pv_t_wave / c, pv_t_env / c,
                           picosid::sp_t_after3 / c, picosid::sp_t_one / c,
                           (unsigned long)picosid::sp_n_one,
                           picosid::sp_n_one ? double(picosid::sp_t_one) / picosid::sp_n_one : 0.,
                           picosid::sp_t_write / c, (unsigned long)picosid::sp_n_write,
                           picosid::sp_n_write ? double(picosid::sp_t_write) / picosid::sp_n_write : 0.,
                           testWaitCycles / c, picosid::sp_t_frame / c,
                           picosid::sp_n_frame ? double(picosid::sp_t_frame) / picosid::sp_n_frame : 0.);
                    printf("# whole-batch fallback %.1f per SID cycle (%lu for a sync, %lu for ring0, %.0f each); "
                           "oscillators v1/v2/v3 %.1f/%.1f/%.1f, envelopes %.1f/%.1f/%.1f\n",
                           pv_t_fall / c, (unsigned long)pv_n_sync, (unsigned long)pv_n_ring0,
                           (pv_n_sync + pv_n_ring0) ? double(pv_t_fall) / (pv_n_sync + pv_n_ring0) : 0.,
                           pv_t_w[0] / c, pv_t_w[1] / c, pv_t_w[2] / c, pv_t_e[0] / c, pv_t_e[1] / c, pv_t_e[2] / c);
                    const double b = picosid::sp_n_clock3 ? double(picosid::sp_n_clock3) : 1.;
                    printf("# slow batches per voice (osc exact / env exact / env frozen / osc shift), of %lu:", (unsigned long)picosid::sp_n_clock3);
                    for (int i = 0; i < 3; i++)
                        printf(" v%d %.1f/%.1f/%.1f/%.1f%%", i + 1, 100. * pv_n_path[i][0] / b, 100. * pv_n_path[i][1] / b,
                               100. * pv_n_path[i][2] / b, 100. * pv_n_path[i][3] / b);
                    printf("\n");
                    for (int i = 0; i < 3; i++)
                        printf("# v%d fast branches plain/pulldown/test/general %.1f/%.1f/%.1f/%.1f%%, run computed in %.1f%% of batches, runs 0-2/3-8/9-29/30+: %lu/%lu/%lu/%lu\n",
                               i + 1, 100. * pv_n_branch[i][0] / b, 100. * pv_n_branch[i][1] / b, 100. * pv_n_branch[i][2] / b,
                               100. * pv_n_branch[i][3] / b, 100. * pv_n_runcalc[i] / b, (unsigned long)pv_n_runlen[i][0],
                               (unsigned long)pv_n_runlen[i][1], (unsigned long)pv_n_runlen[i][2], (unsigned long)pv_n_runlen[i][3]);
                    for (int i = 0; i < 3; i++)
                    {
                        const uint32_t* t = pv_t_cat[i];
                        const uint32_t nf[4] = { pv_n_branch[i][0], pv_n_branch[i][1], pv_n_branch[i][2], pv_n_branch[i][3] };
                        printf("# v%d per SID cycle: plain %.1f, pulldown %.1f, test %.1f, general %.1f, shift %.1f, exact %.1f, run calc %.1f; per batch: %.0f/%.0f/%.0f/%.0f/%.0f/%.0f/%.0f\n",
                               i + 1, t[0] / c, t[1] / c, t[2] / c, t[3] / c, t[4] / c, t[5] / c, pv_t_runcalc[i] / c,
                               nf[0] ? double(t[0]) / nf[0] : 0., nf[1] ? double(t[1]) / nf[1] : 0., nf[2] ? double(t[2]) / nf[2] : 0.,
                               nf[3] ? double(t[3]) / nf[3] : 0., pv_n_path[i][3] ? double(t[4]) / pv_n_path[i][3] : 0.,
                               pv_n_path[i][0] ? double(t[5]) / pv_n_path[i][0] : 0., pv_n_runcalc[i] ? double(pv_t_runcalc[i]) / pv_n_runcalc[i] : 0.);
                    }
                    for (int i = 0; i < 3; i++)
                        printf("# v%d envelope per batch: fast %.0f (%.1f%%), frozen %.0f (%.1f%%), exact %.0f (%.1f%%)\n", i + 1,
                               pv_n_ecat[i][0] ? double(pv_t_ecat[i][0]) / pv_n_ecat[i][0] : 0., 100. * pv_n_ecat[i][0] / b,
                               pv_n_ecat[i][1] ? double(pv_t_ecat[i][1]) / pv_n_ecat[i][1] : 0., 100. * pv_n_ecat[i][1] / b,
                               pv_n_ecat[i][2] ? double(pv_t_ecat[i][2]) / pv_n_ecat[i][2] : 0., 100. * pv_n_ecat[i][2] / b);
                }
#endif
                break;
            }
            }
        }

        // the audio ring: the PWM period is the measured one (audioPeriod) trimmed by the
        // smoothed fill, at most 0.5% (over half full: shorter). Its fraction is dithered: TOP
        // or TOP + 1 (a new TOP takes effect at the next wrap). An underrun (core 1 stalled
        // more than ~4 ms, or no bus clock): the last level ahead, the ring half full again.
        {
            const uint32_t read = audioRead();
            const uint32_t fill = (audioWrite - read) & (AUDIO_RING_SIZE - 1);
            if (fill < 32 || fill > AUDIO_RING_SIZE - 32)
            {
                for (uint32_t i = 0; i < AUDIO_TARGET; i++)
                    audioRing[(read + 8 + i) & (AUDIO_RING_SIZE - 1)] = audioLast;
                audioWrite = read + 8 + AUDIO_TARGET;
                audioFillAvg = int32_t(AUDIO_TARGET) << 8;
                audioResyncs++;
            }
            else
            {
                audioFillAvg += ((int32_t(fill) << 8) - audioFillAvg) >> 6;
                // 512 frames off half: 0.1% (~1.1 of TOP at 1/4)
                int32_t trim = (int32_t(AUDIO_TARGET << 8) - audioFillAvg) * int32_t(audioPeriod >> 16) / 2000;
                const int32_t maxTrim = int32_t(audioPeriod / 200);
                trim = trim > maxTrim ? maxTrim : trim < -maxTrim ? -maxTrim : trim;
                const uint32_t period = uint32_t(int32_t(audioPeriod) + trim);
                audioDither += period & 0xffff;
                const uint32_t top = (period >> 16) - 1 + (audioDither >> 16);
                audioDither &= 0xffff;
                if (top != audioTop)
                {
                    audioTop = top;
                    pwm_set_wrap(slice, uint16_t(top));
                }
            }
        }

        tud_task();
        textPump();

        if (audioMuted != shownMuted)
        {
            shownMuted = audioMuted;
            printf("# output %s\n", shownMuted ? "muted (command $09)" : "unmuted");
        }
        // configuration commands from core 0 (the mailbox)
        {
            bool changed = false;
            for (int k = 1; k < 8; k++)
                changed |= mailbox.count[k] != seenCount[k];
            if (changed)
            {
                sc_settings s;
                uint8_t potRaw;
                uint32_t q;
                do
                {
                    q = mailbox.seq;
                    __dmb();
                    s = mailbox.s;
                    potRaw = mailbox.potRaw;
                    __dmb();
                } while ((q & 1) || q != mailbox.seq);
                static const char* const names[] = { "-", "profile", "save", "sample loudness",
                                                     "POT", "identify", "defaults", "?" };
                for (int k = 1; k < 8; k++)
                {
                    const uint32_t c = mailbox.count[k];
                    if (c == seenCount[k])
                        continue;
                    seenCount[k] = c;
                    printf("# config: %s\n", names[k]);
                    if (k == SC_EV_SAVE)
                    {
                        const int r = sl_save(&settingsFlash, &s);
                        printf("# settings saved%s\n", r == 2 ? " (the log was full: erased)" : "");
                    }
                }
                printSettings(s, potRaw);
                // the POT modes: their windows and scales (a running measurement restarts)
                {
                    const uint32_t w0 = potWindow[0], w1 = potWindow[1];
                    potSetModes(s.potMode, s.potTrim);
                    if (potRunning && (w0 != potWindow[0] || w1 != potWindow[1]))
                        potPioStart();
                }
                // a new profile: built here, the filter stopped meanwhile (core 0 goes on,
                // the ring drops frames and resyncs afterwards). The sample loudness, the raw
                // POT readout and the calibration aren't used yet.
                if (s.profile != activeProfile && s.profile < pf_profile_count())
                    switchProfile(s.profile);
            }
        }
        if (fwRequest)
            runUpdate(audioLast);
        if (fwConfirm)
            runConfirm();
        if (onTrial && time_us_64() > TRIAL_US)
            fwReboot("not confirmed within 30 s: back to the firmware we had");
#if PICOSID_BOOTSEL_FALLBACK
        // a fresh flash that never got USB up: back to BOOTSEL for the next one. Only on
        // the first boot after a UF2 copy, so the C64 without a PC (or a PC that sleeps)
        // never sends a working board there.
        if (tud_mounted())
            usbSeen = true;
        if (justFlashed && !usbSeen && absolute_time_diff_us(core1Start, get_absolute_time()) > 20000000)
            reset_usb_boot(0, 0);
        // the watchdog: fed only while core 0 makes progress too
        if (absolute_time_diff_us(nextBeatCheck, get_absolute_time()) >= 0)
        {
            nextBeatCheck = delayed_by_ms(nextBeatCheck, 100);
            const uint32_t beat = core0Beat;
            if (beat != lastBeat)
                watchdog_update();
            lastBeat = beat;
        }
#endif
        const int key = getchar_timeout_us(0);
        if (key == 'F' || key == 'G' || key == 'E' || key == 'W' || key == 'R')
            flashChurn(60, key);
        if (key == 'i')
        {
            printf("# boot: %s%s\n", bootPartition < 0 ? "no partition table" :
                   otherSlot(bootPartition) < 0 ? "a partition (not an A/B pair)" :
                   bootPartition < otherSlot(bootPartition) ? "slot A" : "slot B",
                   onTrial ? ", on trial (not confirmed yet)" : "");
            {
                boot_info_t bi{};
                const bool got = rom_get_boot_info(&bi);
                // the boot ROM's word: diagnostic partition, boot type, partition, TBYB flags
                printf("# boot info:%s word %08lx diagnostic %08lx params %08lx %08lx\n",
                       got ? "" : " (none)", (unsigned long)bi.boot_word,
                       (unsigned long)bi.boot_diagnostic, (unsigned long)bi.reboot_params[0],
                       (unsigned long)bi.reboot_params[1]);
            }
            printf("# boot: core 1 started %lu ms after the boot%s%s\n",
                   (unsigned long)core1StartMs, *bootErase ? "; the other slot: " : "", bootErase);
            if ((lastFault[0] >> 16) == 0xfa17)
                printf("# last fault: core %lu, exc_return %02lx, PC %08lx, LR %08lx, CFSR %08lx, "
                       "BFAR %08lx, HFSR %08lx\n", (unsigned long)((lastFault[0] >> 8) & 0xff),
                       (unsigned long)(lastFault[0] & 0xff), (unsigned long)lastFault[1],
                       (unsigned long)lastFault[2], (unsigned long)lastFault[3],
                       (unsigned long)lastFault[4], (unsigned long)lastFault[5]);
            {
                uint32_t untouched = 0;
                while (untouched < 2048 && core1Stack[untouched] == 0x5717c0deu)
                    untouched++;
                printf("# core 1 stack: %lu of 8192 bytes used at most\n",
                       (unsigned long)((2048 - untouched) * 4));
                printf("# fake OSC3: %lu runs, %lu cut short by a write (%lu interrupts, %lu writes, last %lx)\n",
                       (unsigned long)fakeRuns, (unsigned long)fakeCut, (unsigned long)fakeIrqs,
                       (unsigned long)fakeWords, (unsigned long)fakeLast);
            }
            printf("# chip: RP2350 stepping A%lu (SYSINFO CHIP_ID %08lx)\n",
                   (unsigned long)rp2350_chip_version(), (unsigned long)reg32(0x40000000));
            printSettings(cfg.s, cfg.potRaw);   // a racy read of core 0's copy: fine here
            printProfile();
        }
        if (key == 'd')
            dumpProfile();
        if (key == 'o' && !outLog)
        {
            outLog = static_cast<uint16_t*>(std::malloc(OUT_LOG_SIZE * 2 + OUT_LOG_SIZE / 64 * 4));
            outLogTime = outLog ? reinterpret_cast<uint32_t*>(outLog + OUT_LOG_SIZE) : nullptr;
            outLogCount = 0;
            outLogPrinted = 0;
            printf(outLog ? "# output log: the next %lu outputs\n" : "# output log: no memory\n",
                   (unsigned long)OUT_LOG_SIZE);
        }
        if (outLog && outLogCount >= OUT_LOG_SIZE)
        {
            // a line (~340 bytes) at a time while the console ring has room
            // (room left for the status lines)
            while (outLogPrinted < OUT_LOG_SIZE && textFree() > 1024)
            {
                const uint32_t i = outLogPrinted;
                char line[400];
                int n = snprintf(line, sizeof line, "O %lu", (unsigned long)outLogTime[i >> 6]);
                for (uint32_t k = 0; k < 64; k++)
                    n += snprintf(line + n, sizeof line - n, " %04x", outLog[i + k]);
                printf("%s\n", line);
                outLogPrinted += 64;
            }
            if (outLogPrinted >= OUT_LOG_SIZE)
            {
                printf("# output log end\n");
                std::free(outLog);
                outLog = nullptr;
            }
        }
        if (key == 'w' && accessLog)
        {
            accessLogStop = true;
            busy_wait_us_32(2000);      // core 0 finishes an entry it began (no sleep_ms:
                                        // its alarm would run on core 0, interrupts off)
        }
        else if (key == 'w')
        {
            auto* p = static_cast<uint32_t*>(std::malloc(ACCESS_LOG_SIZE * 8));
            if (p)
            {
                accessLogCount = 0;
                accessLogTail = 0;
                accessLogStop = false;
                __dmb();
                accessLog = p;
                printf("# access log: streaming until the next 'w'\n");
            }
            else
                printf("# access log: no memory\n");
        }
        if (accessLog)
        {
            uint32_t* p = accessLog;
            const uint32_t count = accessLogCount;
            __dmb();
            if (count - accessLogTail > ACCESS_LOG_SIZE / 2)
            {
                printf("# access log overrun: %lu lost\n", (unsigned long)(count - accessLogTail));
                accessLogTail = count;
            }
            // a few a pass: the frames come first
            for (int k = 0; k < 24 && accessLogTail != count && textFree() > 64; k++, accessLogTail++)
            {
                const uint32_t i = accessLogTail & (ACCESS_LOG_SIZE - 1);
                const uint32_t d = p[2 * i], pins = p[2 * i + 1];
                const unsigned reg = (pins >> picosid::BUS_ADDR_SHIFT) & 31, value = pins & 0xff;
                if (pins & (1u << PIN_RW))
                    printf("r %lu %u %u\n", (unsigned long)d, reg, value);
                else
                    printf("%lu %u %u\n", (unsigned long)d, reg, value);
            }
            if (accessLogStop && accessLogTail == accessLogCount)
            {
                printf("# access log end\n");
                accessLog = nullptr;
                __dmb();
                std::free(p);
            }
        }
        // 'p': the POT levels on/off, 4 lines a second (passive); 'P': one discharge curve
        static bool probing = false;
        static absolute_time_t nextProbe;
        if (key == 'p' || key == 'P')
        {
            if (potRunning)
                potPioStop();           // the probes take the pins ('m' starts it again)
            if (key == 'p')
                probing = !probing;
            if (probing || key == 'P')
            {
                adc_init();
                for (uint pin : { PIN_POTX, PIN_POTY })
                {
                    gpio_init(pin);
                    potApplyPull(pin);
                }
                nextProbe = get_absolute_time();
            }
            if (key == 'P')
            {
                const int keep = potPull;
                for (potPull = 0; potPull < 3; potPull++)
                {
                    printf("# pot probe with %s\n", potPullName[potPull]);
                    potCurvePrint();
                }
                potPull = keep;
            }
            else
                printf("# pot levels %s\n", probing ? "on" : "off");
        }
        // 'A': both POT pins analog only (the input buffer off: RP2350-E9's leakage can't
        // hold them), their ADC levels 4 times a second until 'A' again
        static bool analogOnly = false;
        static absolute_time_t nextAnalog;
        if (key == 'A')
        {
            analogOnly = !analogOnly;
            if (analogOnly)
            {
                probing = false;
                adc_init();
                for (uint pin : { PIN_POTX, PIN_POTY })
                {
                    adc_gpio_init(pin);             // function NULL, input buffer off
                    gpio_set_pulls(pin, false, false);
                }
                nextAnalog = get_absolute_time();
            }
            printf("# pot pins analog only: %s\n", analogOnly ? "on" : "off");
        }
        if (analogOnly && absolute_time_diff_us(nextAnalog, get_absolute_time()) >= 0)
        {
            nextAnalog = delayed_by_ms(nextAnalog, 250);
            uint16_t v[2];
            for (int i = 0; i < 2; i++)
            {
                adc_select_input(PIN_POTX - 26 + i);
                uint32_t sum = 0;
                for (int k = 0; k < 16; k++)
                    sum += adc_read();
                v[i] = static_cast<uint16_t>(sum / 16);
            }
            printf("# analog: X %4.2f V   Y %4.2f V\n", v[0] * 3.3 / 4096., v[1] * 3.3 / 4096.);
        }
        if (probing && absolute_time_diff_us(nextProbe, get_absolute_time()) >= 0)
        {
            nextProbe = delayed_by_ms(nextProbe, 250);
            potLevelPrint();
        }
        // 'm': the PIO POT measurement off / on with the counts printed (it starts at power-on,
        // quiet; the probes above take the pins back: 'm' off first)
        static absolute_time_t nextPotPrint;
        static bool potPrint = false;
        if (key == 'M')
        {
            potWide = !potWide;
            potSetModes(cfg.s.potMode, cfg.s.potTrim);
            printf("# pot windows %lu/%lu (restart m)\n", (unsigned long)potWindow[0],
                   (unsigned long)potWindow[1]);
        }
        if (key == 'm')
        {
            if (potRunning)
                potPioStop();
            else
            {
                potPioStart();
                potPrint = true;
                nextPotPrint = get_absolute_time();
            }
            printf("# pot pio %s (windows %lu/%lu Phi2 cycles, %s)\n", potRunning ? "on" : "off",
                   (unsigned long)potWindow[0], (unsigned long)potWindow[1], potPullName[potPull]);
        }
        if (potRunning)
        {
            potPioPoll();
            if (potPrint && absolute_time_diff_us(nextPotPrint, get_absolute_time()) >= 0)
            {
                nextPotPrint = delayed_by_ms(nextPotPrint, 250);
                potPioPrint();
            }
        }
        // 'c': a chip switch from the console (a test: the C64's settings don't follow): the
        // reference 6581 profile <-> the first 8580 one
        if (key == 'c')
            switchProfile(active8580 ? referenceProfile : pf_profile6581_count());
        // 'e': GPIO 9's pull-up on/off (a test: does the ENV FIX pin connect the POT lines?)
        if (key == 'e')
        {
            static bool up9 = false;
            up9 = !up9;
            gpio_init(9);
            gpio_set_pulls(9, up9, false);
            printf("# GPIO 9: %s\n", up9 ? "pull-up" : "no pull");
        }
        if (key == 'x')
        {
            adc_init();
            potScanPrint();
        }
        if (key == 'u')
        {
            potPull = (potPull + 1) % 3;
            printf("# pot pins: %s\n", potPullName[potPull]);
        }
        if (key >= '1' && key <= '3')
        {
            voiceMute ^= 1u << (key - '1');
            printf("# voices muted: %s%s%s\n", (voiceMute & 1) ? "1 " : "", (voiceMute & 2) ? "2 " : "",
                   (voiceMute & 4) ? "3" : "");
        }
        if (key == 'O')
        {
            approxForce = !approxForce;
            core0.pv.approx = approxForce;      // racy with core 0: a test switch only
            printf("# overload rule: %s\n", approxForce ? "always on (O again: automatic)" : "automatic");
        }
        // the self-test of the active chip: a 6581 profile's on the reference profile (its
        // average pulldowns: every 6581 profile's, the same table), an 8580's on itself
#if PICOSID_LEAN
        if (key == 't')
            printf("# no self-test in this build (PICOSID_LEAN)\n");
#else
        if (key == 't' && !testRequest && !testPulldowns)
        {
            test8580 = active8580;
            if (test8580 || pulldownKind == 1)
                testPulldowns = pulldowns;
            else
            {
                testPulldownsHeap = reSIDfp::WaveformCalculator::buildPulldownTable(reSIDfp::MOS6581,
                                                                                   reSIDfp::AVERAGE);
                testPulldowns = (*testPulldownsHeap)[0];
            }
            printf("# self-test: the dump through core 0 and core 1...\n");
            __dmb();
            testRequest = true;
        }
#endif
        if (!testRequest && testPulldowns)      // core 0 is done with them
        {
            testPulldowns = nullptr;
            if (testPulldownsHeap)
            {
                testPulldownsHeap.reset();
                reSIDfp::WaveformCalculator::dropUnusedPulldownTables();
            }
        }
        if (absolute_time_diff_us(nextStatus, get_absolute_time()) >= 0)
        {
            nextStatus = delayed_by_ms(nextStatus, 1000);
            const uint32_t stalls = pioStalls, waits = ringWaits, dropped = sink.dropped;
            const uint32_t idle = core0IdleCycles, t = now();
            const uint32_t idleDelta = idle - lastIdle, spanDelta = t - lastStatusT;
            // the PWM period: CPU cycles per frame over this second (the bus's own rate), if
            // the bus ran all of it at about the nominal rate (not the self-test's speed)
            {
                const uint32_t n = frames - lastFrames;
                const uint64_t q = n ? (uint64_t(spanDelta) << 16) / n : 0;
                const uint64_t nominal = uint64_t(PWM_WRAP + 1) << 16;
                // one second is noisy (core 0 falls behind the bus and catches up): a long
                // average, seconds more than 0.5% off left out; 4 such in a row (another
                // clock, PAL to NTSC): the new one
                if (!testing && !testedThisSecond && q > nominal * 7 / 8 && q < nominal * 9 / 8)
                {
                    const int32_t diff = int32_t(uint32_t(q) - audioPeriod);
                    const int32_t limit = int32_t(audioPeriod / 200);
                    if (!audioLocked || audioMisses >= 4)
                    {
                        audioPeriod = uint32_t(q);
                        audioLocked = true;
                        audioMisses = 0;
                    }
                    else if (diff > limit || diff < -limit)
                        audioMisses++;
                    else
                    {
                        audioPeriod = uint32_t(int32_t(audioPeriod) + diff / 16);
                        audioMisses = 0;
                    }
                }
                testedThisSecond = testing;
            }
            const uint32_t busyPermille = idleDelta >= spanDelta ? 0 :
                1000u - static_cast<uint32_t>(uint64_t(idleDelta) * 1000u / spanDelta);
            printf("# %lu frames/s, core 0 busy %lu.%lu%%, dropped %lu, PIO stalls %lu, bus lag max "
                   "%lu/1024, core 0 waits %lu, ring max %lu, resyncs %lu, audio fill %lu (min %lu), PWM "
                   "period %lu.%03lu, audio resyncs %lu, out %lu-%lu dc %ld, overloads %lu\n",
                   (unsigned long)(frames - lastFrames), (unsigned long)(busyPermille / 10),
                   (unsigned long)(busyPermille % 10), (unsigned long)(dropped - lastDropped),
                   (unsigned long)(stalls - lastStalls), (unsigned long)busLagMax,
                   (unsigned long)(waits - lastWaits), (unsigned long)sink.maxFill,
                   (unsigned long)resyncs,
                   (unsigned long)((audioWrite - audioRead()) & (AUDIO_RING_SIZE - 1)),
                   (unsigned long)audioFillMin, (unsigned long)(audioPeriod >> 16),
                   (unsigned long)(((audioPeriod & 0xffff) * 1000u) >> 16), (unsigned long)audioResyncs,
                   (unsigned long)outMin, (unsigned long)outMax, (long)(audioDc >> 8), (unsigned long)overloads);
            outMin = 65535;
            outMax = 0;
            audioFillMin = AUDIO_RING_SIZE;
            lastFrames = frames;
            lastIdle = idle;
            lastStatusT = t;
            lastStalls = stalls;
            lastWaits = waits;
            lastDropped = dropped;
            sink.maxFill = 0;           // racy with core 0: only a rough figure
            busLagMax = 0;
        }
    }
}

} // namespace

// A fault: the core, PC, LR and the fault status into the watchdog's scratch registers
// (they survive a reboot), then a plain reboot; 'i' prints them.
extern "C" void picosidFault(const uint32_t* sp, uint32_t excReturn)
{
    watchdog_hw->scratch[0] = 0xfa170000u | (get_core_num() << 8) | (excReturn & 0xff);
    watchdog_hw->scratch[1] = sp[6];                                // PC
    watchdog_hw->scratch[2] = sp[5];                                // LR
    watchdog_hw->scratch[3] = *reinterpret_cast<volatile uint32_t*>(0xE000ED28u);    // CFSR
    watchdog_hw->scratch[5] = *reinterpret_cast<volatile uint32_t*>(0xE000ED38u);    // BFAR
    watchdog_hw->scratch[6] = *reinterpret_cast<volatile uint32_t*>(0xE000ED2Cu);    // HFSR
    // not a hang: a plain reboot, not BOOTSEL; but a crash soon after boot would come again
    // at every boot (before USB, unreachable): then the next boot waits in BOOTSEL (scratch
    // 7: watchdog_reboot(0, ...) zeroes 4, and leaves 5-7; the bootrom reads 7 only with its
    // own magic in 4)
    watchdog_hw->scratch[7] = time_us_32() < 30u * 1000 * 1000 ? 0xb00c7a54u : 0;
    watchdog_reboot(0, 0, 0);
    for (;;)
        ;
}
extern "C" __attribute__((naked)) void isr_hardfault()
{
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n mov r1, lr\n"
                   "b picosidFault\n");
}

int main()
{
    for (int i = 0; i < 4; i++)
        lastFault[i] = watchdog_hw->scratch[i];
    lastFault[4] = watchdog_hw->scratch[5];
    lastFault[5] = watchdog_hw->scratch[6];
    // the slot we run from, and the trial (try before you buy, after an update)
    {
        boot_info_t bi;
        if (rom_get_boot_info(&bi))
        {
            bootPartition = bi.partition;
            onTrial = !(bi.tbyb_and_update_info & 0x80) &&
                      (bi.tbyb_and_update_info & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING);
        }
    }
    mapRawFlash();
    // Started after a UF2 copy over USB (a flash update boot, not on trial): this image
    // stays, the other slot's is made unbootable. (With no versions in the images, the boot
    // ROM's own erase on such a boot isn't certain.)
    if (bootPartition >= 0 && !onTrial && rom_get_last_boot_type() == BOOT_TYPE_FLASH_UPDATE)
        bootErase = eraseOtherSlot();
#if PICOSID_BOOTSEL_FALLBACK
    // The watchdog timed out (a core hung or crashed): wait in BOOTSEL for a new firmware.
    // Only a timeout counts (the TIMER reason), with the magic our watchdog_enable left in
    // scratch 4: the bootrom's own reboots (after a UF2 copy, reset_usb_boot) use FORCE,
    // and the scratch register survives them. Cleared here, so a stale magic can't send a
    // later reboot back to BOOTSEL.
    const bool hung = (watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) &&
                      watchdog_hw->scratch[4] == 0x6ab73121u;   // WATCHDOG_NON_REBOOT_MAGIC
    // a fault in the first 30 s after the last boot (picosidFault)
    const bool bootCrash = watchdog_hw->scratch[7] == 0xb00c7a54u;
    watchdog_hw->scratch[4] = 0;
    watchdog_hw->scratch[7] = 0;
    // With the slots none of this: a board in a closed case must never wait in BOOTSEL. A
    // hang or a crash of an image on trial is a plain reboot, and the boot ROM starts the
    // old slot (a hang: our watchdog; a crash: picosidFault).
    if (bootPartition < 0)
    {
        if (bootCrash)
            reset_usb_boot(0, 0);
        justFlashed = rom_get_last_boot_type() == BOOT_TYPE_FLASH_UPDATE;
        if (hung)
            reset_usb_boot(0, 0);
    }
#endif
    // cleared only now: a boot crash's record survives BOOTSEL, for the next firmware's 'i'
    watchdog_hw->scratch[0] = 0;
    // 300 MHz at 1.30 V
    vreg_set_voltage(VREG_VOLTAGE_1_30);
    sleep_ms(10);
    set_sys_clock_khz(SYS_KHZ, true);
    sleep_ms(10);

    reg32(0xE000EDFC) |= 1u << 24;     // DEMCR.TRCENA
    reg32(0xE0001000) |= 1u;           // DWT_CTRL.CYCCNTENA

    // the bus pins: plain inputs, no pulls (the C64 drives them)
    // (and POT X/Y: no pull-down loading the lines; the probe drives them only on 'p')
    const uint pins[] = { 0, 1, 2, 3, 4, 5, 6, 7, PIN_CS, PIN_PHI2, PIN_RW, PIN_RES,
                          21, 22, 23, 24, 25, PIN_POTX, PIN_POTY };
    for (uint p : pins)
    {
        gpio_init(p);
        gpio_set_dir(p, GPIO_IN);
        gpio_disable_pulls(p);
    }

    // the saved settings (before the cores start: the flash is free)
    // the default profiles: each model's average (6581: 22 chips, profile 0; 8580: 10 chips,
    // the first 8580); the reference profile is found for the build check
    sc_init(&cfg, pf_profile_count());
    for (int i = 0; i < pf_profile_count(); i++)
        if (std::strcmp(pf_profile_name(i), pfParamsProfile) == 0)
            referenceProfile = i;
    cfg.defaultProfile = 0;
    // the 8580s follow the first 6581s; 6581s added later come after them (the numbers
    // never move: docs/config-protocol.md)
    cfg.first8580 = cfg.profileCount;
    for (int i = 0; i < cfg.profileCount; i++)
        if (pf_profile_is8580(i))
        {
            cfg.first8580 = i;
            break;
        }
    cfg.end8580 = cfg.first8580 + pf_profile8580_count();
    cfg.default8580 = static_cast<uint8_t>(cfg.first8580 < cfg.profileCount ? cfg.first8580 : 0);
    if (sl_load(&settingsFlash, &cfg.s))
        sc_settle(&cfg);                // older records: the model from their profile
    else
        sc_reset(&cfg);
    sl_maintain(&settingsFlash, &cfg.s);    // a full log is erased now, not during play

    waves = reSIDfp::WaveformCalculator::getInstance()->getWaveTable();
    fakeWaves = (*waves)[0];
    buildProfile(cfg.s.profile);        // before the cores start (printed on 'i')
    sink.sh = &shared;
    sink.lossy = true;                  // on the bus core 0 never waits for core 1
    core0.init(&sink, builtOsc, builtEnv, (*waves)[0], pulldowns, rateDiv(), !active8580);
    core0.muteFlag = &audioMuted;

    // USB: started here (stdio_usb_init refuses any core but the default alarm pool's, and
    // on core 1 it returned false without starting USB: no console in the first builds),
    // then its interrupt is handed to core 1, which runs tud_task(). Late, so the host's
    // enumeration doesn't wait on the profile's build.
    stdio_init_all();
    // printf through the console ring (textOut), not stdio_usb's waiting write
    stdio_set_driver_enabled(&stdio_usb, false);
    stdio_set_driver_enabled(&textDriver, true);
    irq_set_enabled(USBCTRL_IRQ, false);

    pioStart();
    readStart();
    core0.regs = &sidRegs;
    // core 1's stack in main RAM: scratch X (its default) holds the filter's code
    for (uint32_t& x : core1Stack)
        x = 0x5717c0deu;                // painted: 'i' prints how deep core 1 has been
    multicore_launch_core1_with_stack(core1Main, core1Stack, sizeof core1Stack);
    core0Loop();
}
