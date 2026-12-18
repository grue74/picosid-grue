/*
 * picosid-grue: what the SID's registers read as, kept as a 32-byte file for the read path
 * (the PIO and DMA serve a read straight from it; core 0 keeps it current).
 *
 * As residfp (SID::read, SidCore::read):
 * - $19/$1A: POT X/Y. $1B/$1C: OSC3/ENV3 (core 0 stores them after each batch).
 * - Every other register reads as the bus value: the last value written to the SID or read
 *   from $19-$1C. It fades to 0 after modelTTL cycles (6581: 0x1D00, 8580: 0xA2000).
 *   Reading such a register halves the time left.
 * Core 0 applies a read's effects after the read was served (it learns of reads from the
 * bus words); a later read sees them as on the chip.
 *
 * The bus value is filled into the file with stores that never touch $19-$1C, so a read
 * served in the middle of an update can't see a wrong POT or voice 3 value.
 *
 * hwWrites (the board): the reads of the bus value are served from busByte, and the write
 * watcher (core/readpio.h) stores every written byte there itself, at once. Core 0 then only
 * fades it (if no newer write came meanwhile) and sets it on reads of $19-$1C.
 *
 * The identify answer (showId): $1D-$1F read as id[] until the next write. With hwWrites,
 * by pointing the read table's entries there (table); else in the file itself.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_SIDREGS_H
#define PICOSID_SIDREGS_H

#include <cstdint>
#include <cstring>

namespace picosid
{

struct SidRegs
{
    static constexpr int32_t TTL_6581 = 0x01d00;
    static constexpr int32_t TTL_8580 = 0xa2000;

    alignas(32) volatile uint8_t file[32];
    volatile uint8_t busByte = 0;   ///< the bus value as served (hwWrites)
    bool hwWrites = false;          ///< busByte written by the write watcher's DMA
    uint8_t id[3] = {};             ///< the identify answer, $1D-$1F
    bool idShown = false;
    const volatile uint8_t* volatile* table = nullptr;  ///< the read table (hwWrites)
    uint8_t busValue = 0;
    int32_t ttl = 0;
    int32_t modelTTL = TTL_6581;

    /// the model's TTL from now on (a profile switch to the other chip)
    void setModel(bool is6581) { modelTTL = is6581 ? TTL_6581 : TTL_8580; }

    void init(bool is6581)
    {
        modelTTL = is6581 ? TTL_6581 : TTL_8580;
        busValue = 0;
        busByte = 0;
        ttl = 0;
        hideId();
        for (int i = 0; i < 32; i++)
            file[i] = 0;
        file[0x19] = file[0x1a] = 0xff;     // no paddles
    }

    /// $1D-$1F read as a, b, c until the next write
    void showId(uint8_t a, uint8_t b, uint8_t c)
    {
        id[0] = a; id[1] = b; id[2] = c;
        idShown = true;
        if (hwWrites && table)
            for (int i = 0; i < 3; i++)
                table[0x1d + i] = &id[i];
        else
            for (int i = 0; i < 3; i++)
                file[0x1d + i] = id[i];
    }

    void hideId()
    {
        if (!idShown)
            return;
        idShown = false;
        if (hwWrites && table)
            for (int i = 0; i < 3; i++)
                table[0x1d + i] = &busByte;
        // else: the next fill() overwrites them
    }

    /// the bus value into every register that reads as it ($00-$18, $1D-$1F)
    void fill(uint8_t v)
    {
        const uint32_t w = v * 0x01010101u;
        volatile uint32_t* f = reinterpret_cast<volatile uint32_t*>(file);
        f[0] = w; f[1] = w; f[2] = w; f[3] = w; f[4] = w; f[5] = w;     // $00-$17
        file[0x18] = v;
        file[0x1d] = v;
        file[0x1e] = v;
        file[0x1f] = v;
        busByte = v;
    }

    void setBus(uint8_t v)
    {
        busValue = v;
        ttl = modelTTL;
        fill(v);
    }

    /// a write to any register
    void write(uint8_t value)
    {
        hideId();
        if (hwWrites)
        {
            busValue = value;       // busByte has it already (or will in a moment)
            ttl = modelTTL;
        }
        else
            setBus(value);
    }

    /// a read's effects (after it was served from the file)
    void read(int reg)
    {
        if (reg >= 0x19 && reg <= 0x1c)
            setBus(file[reg]);
        else
            ttl /= 2;
    }

    /// n cycles passed
    void age(int32_t n)
    {
        if (ttl != 0)
        {
            ttl -= n;
            if (ttl <= 0)
            {
                ttl = 0;
                if (hwWrites)
                {
                    // a newer write (core 0 hasn't seen yet) stays
                    if (busByte == busValue)
                        busByte = 0;
                }
                else
                    fill(0);
                busValue = 0;
            }
        }
    }

    void voice3(uint8_t osc3, uint8_t env3)
    {
        file[0x1b] = osc3;
        file[0x1c] = env3;
    }

    void pots(uint8_t x, uint8_t y)
    {
        file[0x19] = x;
        file[0x1a] = y;
    }
};

} // namespace picosid

#endif
