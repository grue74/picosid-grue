/*
 * picosid-grue host tools: VICE register dumps in, WAV files out.
 *
 * Copyright 2026 Jarkko Lehti. GPL v2 or later.
 */

#ifndef PICOSID_DUMPFILE_H
#define PICOSID_DUMPFILE_H

#include <cstdint>
#include <cstdio>
#include <vector>

#include "testscript.h"

namespace picosid
{

constexpr int SAMPLE_RATE = 48000;

/// Reads a dump in VICE's "dump" sound device format: one write per line, all decimal,
/// "<cycles since the previous write> <register> <value>". Writes to a second SID
/// (registers above $1f) are dropped, but their cycles still count.
inline bool readDump(const char* path, std::vector<Write>& writes)
{
    FILE* f = std::fopen(path, "r");
    if (!f)
        return false;
    char line[256];
    uint64_t pending = 0;
    while (std::fgets(line, sizeof line, f))
    {
        unsigned long delta;
        unsigned reg, value;
        if (std::sscanf(line, "%lu %u %u", &delta, &reg, &value) != 3)
            continue;
        pending += delta;
        if (reg < 0x20)
        {
            writes.push_back({static_cast<uint32_t>(pending), static_cast<uint8_t>(reg),
                              static_cast<uint8_t>(value)});
            pending = 0;
        }
    }
    std::fclose(f);
    return true;
}

inline void wavPut16(FILE* f, uint16_t v) { std::fputc(v & 0xff, f); std::fputc(v >> 8, f); }
inline void wavPut32(FILE* f, uint32_t v) { wavPut16(f, v & 0xffff); wavPut16(f, v >> 16); }

/// Writes 16-bit mono PCM at SAMPLE_RATE.
inline bool writeWav(const char* path, const std::vector<int16_t>& samples)
{
    FILE* f = std::fopen(path, "wb");
    if (!f)
        return false;
    const uint32_t bytes = static_cast<uint32_t>(samples.size() * 2);
    std::fwrite("RIFF", 1, 4, f); wavPut32(f, 36 + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f); wavPut32(f, 16);
    wavPut16(f, 1); wavPut16(f, 1); wavPut32(f, SAMPLE_RATE); wavPut32(f, SAMPLE_RATE * 2);
    wavPut16(f, 2); wavPut16(f, 16);
    std::fwrite("data", 1, 4, f); wavPut32(f, bytes);
    for (int16_t s : samples)
        wavPut16(f, static_cast<uint16_t>(s));
    std::fclose(f);
    return true;
}

} // namespace picosid

#endif
