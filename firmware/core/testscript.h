/*
 * picosid-grue: the built-in test as SID register writes, shared by the host renderer
 * and the board's benchmark (so their outputs can be compared).
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_TESTSCRIPT_H
#define PICOSID_TESTSCRIPT_H

#include <cmath>
#include <cstdint>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace picosid
{

constexpr double PAL_CLOCK = 985248.0;

struct Write
{
    uint32_t delta;
    uint8_t reg;
    uint8_t value;
};

// The built-in test, as register writes.
class TestScript
{
public:
    std::vector<Write> writes;

    void w(uint8_t reg, uint8_t value) { writes.push_back({pending, reg, value}); pending = 0; }
    void wait(double seconds) { pending += static_cast<uint32_t>(seconds * PAL_CLOCK); }

    void freq(int v, double hz)
    {
        const unsigned f = static_cast<unsigned>(hz * 16777216.0 / PAL_CLOCK);
        w(v * 7 + 0, f & 0xff);
        w(v * 7 + 1, (f >> 8) & 0xff);
    }
    void pw(int v, unsigned p) { w(v * 7 + 2, p & 0xff); w(v * 7 + 3, (p >> 8) & 0x0f); }
    void adsr(int v, uint8_t ad, uint8_t sr) { w(v * 7 + 5, ad); w(v * 7 + 6, sr); }
    void ctrl(int v, uint8_t c) { w(v * 7 + 4, c); }

    void note(int v, uint8_t wave, double hz, double seconds)
    {
        freq(v, hz);
        ctrl(v, wave | 1);
        wait(seconds);
        ctrl(v, wave);
        wait(0.25);
    }

    TestScript()
    {
        w(0x18, 0x0f);
        for (int v = 0; v < 3; v++)
            adsr(v, 0x09, 0xa9);
        pw(0, 0x800);

        // the four waveforms
        note(0, 0x10, 440, 0.7);   // triangle
        note(0, 0x20, 440, 0.7);   // sawtooth
        note(0, 0x40, 440, 0.7);   // pulse
        note(0, 0x80, 440, 0.7);   // noise

        // pulse width sweep
        freq(0, 220);
        ctrl(0, 0x41);
        for (unsigned p = 0x080; p < 0xf80; p += 0x40)
        {
            pw(0, p);
            wait(0.02);
        }
        ctrl(0, 0x40);
        wait(0.3);

        // combined waveforms
        note(0, 0x30, 330, 0.7);   // triangle + saw
        note(0, 0x50, 330, 0.7);   // triangle + pulse
        note(0, 0x60, 330, 0.7);   // saw + pulse

        // hard sync: voice 1 synced to voice 3, voice 1's pitch swept
        freq(2, 110);
        for (int i = 0; i <= 60; i++)
        {
            freq(0, 220 + i * 20);
            if (i == 0)
                ctrl(0, 0x23);
            wait(0.02);
        }
        ctrl(0, 0x22);
        wait(0.3);

        // ring modulation: voice 1 triangle ring-modulated by voice 3
        freq(2, 170);
        note(0, 0x14, 440, 1.0);

        // three voices at once (a chord, slow attack and release)
        adsr(0, 0x89, 0xa9); adsr(1, 0x89, 0xa9); adsr(2, 0x89, 0xa9);
        freq(0, 261.6); freq(1, 329.6); freq(2, 392.0);
        ctrl(0, 0x21); ctrl(1, 0x11); ctrl(2, 0x41);
        wait(1.2);
        ctrl(0, 0x20); ctrl(1, 0x10); ctrl(2, 0x40);
        wait(1.0);

        // 4-bit volume digi: a 300 Hz sine at 8 kHz, through the master volume
        for (int i = 0; i < 8000; i++)
        {
            const int s = static_cast<int>(std::lround(7.5 + 7.49 * std::sin(i * 2 * M_PI * 300 / 8000)));
            w(0x18, static_cast<uint8_t>(s));
            pending += static_cast<uint32_t>(PAL_CLOCK / 8000);
        }
        w(0x18, 0x0f);
        wait(0.3);
    }

private:
    uint32_t pending = 0;
};

} // namespace picosid

#endif
