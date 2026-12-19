// fwcheck: the firmware update's receiver (core/fwrecv.c, core/fwupdate.c) on the PC.
//
//   fwcheck <picosid.upd> <picosid.bin>
//   fwcheck --dump <sid dump> <picosid.bin> [sid2]
//   (sid2: picoflash wrote to VICE's second SID, registers $20-$3F in the dump)
//
// --dump: picoflash's test build run in VICE (-sounddev dump): every SID write it made goes
// through the configuration protocol (core/sidconfig.c) until the update command, then
// through the receiver. The image must be in the flash at the end, then the reboot frame.
//
// The update file (tools/mkupdate.py) goes byte by byte through the frame collector into
// the worker and a simulated flash (2 MB, erased = 0xff; programming only clears bits). The
// C64's side is simulated as picoflash does it: send a frame, read the answer, send it again
// on a CRC error or when no answer comes.
//
// - A clean update: the image in the area, padded with 0xff; nothing outside it touched.
// - Faults on the bus: a lost byte, an extra byte, a changed byte, a lost answer (the frame
//   sent again), frames out of order, data before a header, a new header half-way.
// - Bad images: too big, a wrong CRC-32, a broken stream, a stream cut short.
// - Flash faults: a sector that doesn't program, a bit read back wrong.
// - Random faults on every frame (many seeds): it must always end with the right image.
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "fwupdate.h"
#include "sidconfig.h"

namespace
{

int failures = 0;

void check(bool ok, const std::string& what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what.c_str());
        failures++;
    }
}

std::vector<uint8_t> readFile(const char* path)
{
    std::vector<uint8_t> d;
    if (FILE* f = std::fopen(path, "rb"))
    {
        uint8_t b[65536];
        size_t n;
        while ((n = std::fread(b, 1, sizeof b, f)) > 0)
            d.insert(d.end(), b, b + n);
        std::fclose(f);
    }
    return d;
}

// ---- the flash ----

constexpr uint32_t FLASH_SIZE = 2u * 1024 * 1024;
constexpr uint32_t AREA_BASE = 0x0ff000, AREA_LIMIT = 0x1fc000;   // the board's staging area

struct Flash
{
    std::vector<uint8_t> mem = std::vector<uint8_t>(FLASH_SIZE, 0xff);
    int failProgramAt = -1;         // this offset's next program fails
    int flipReadAt = -1;            // a read covering this offset gets a bit wrong (once)
    uint32_t erases = 0, programs = 0;
    bool outside = false;           // touched outside the area

    static int erase(void* u, uint32_t off)
    {
        Flash& f = *static_cast<Flash*>(u);
        if (off % FW_SECTOR || off < AREA_BASE || off + FW_SECTOR > AREA_LIMIT)
            f.outside = true;
        if (off + FW_SECTOR > FLASH_SIZE)
            return 1;
        std::memset(&f.mem[off], 0xff, FW_SECTOR);
        f.erases++;
        return 0;
    }
    static int program(void* u, uint32_t off, const uint8_t* d)
    {
        Flash& f = *static_cast<Flash*>(u);
        if (off % FW_SECTOR || off < AREA_BASE || off + FW_SECTOR > AREA_LIMIT)
            f.outside = true;
        if (off + FW_SECTOR > FLASH_SIZE)
            return 1;
        if (int(off) == f.failProgramAt)
        {
            f.failProgramAt = -1;
            return 1;
        }
        for (uint32_t i = 0; i < FW_SECTOR; i++)
            f.mem[off + i] &= d[i];
        f.programs++;
        return 0;
    }
    static void read(void* u, uint32_t off, uint8_t* d, uint32_t n)
    {
        Flash& f = *static_cast<Flash*>(u);
        std::memcpy(d, &f.mem[off], n);
        if (f.flipReadAt >= int(off) && f.flipReadAt < int(off + n))
        {
            d[f.flipReadAt - off] ^= 0x10;
            f.flipReadAt = -1;
        }
    }
    fw_flash ops() { return fw_flash{ this, erase, program, read }; }
};

// ---- the frames ----

struct Frame
{
    uint8_t kind;
    uint16_t number;
    std::vector<uint8_t> data;
};

std::vector<uint8_t> encode(const Frame& f)
{
    std::vector<uint8_t> b = { uint8_t(f.number), uint8_t(f.number >> 8),
                               uint8_t(f.data.size()), uint8_t(f.data.size() >> 8) };
    b.insert(b.end(), f.data.begin(), f.data.end());
    uint16_t crc = fw_crc16(0xffff, &f.kind, 1);
    crc = fw_crc16(crc, b.data(), b.size());
    b.push_back(uint8_t(crc));
    b.push_back(uint8_t(crc >> 8));
    return b;
}

// the update file's frames; the encoding must give the file's bytes back (the CRC as Python's)
std::vector<Frame> parse(const std::vector<uint8_t>& file)
{
    std::vector<Frame> frames;
    size_t at = 0;
    while (at + 5 <= file.size())
    {
        Frame f;
        f.kind = file[at];
        f.number = uint16_t(file[at + 1] | file[at + 2] << 8);
        const size_t n = file[at + 3] | file[at + 4] << 8;
        if (at + 5 + n + 2 > file.size())
            break;
        f.data.assign(file.begin() + at + 5, file.begin() + at + 5 + n);
        const std::vector<uint8_t> e = encode(f);
        check(std::memcmp(e.data(), &file[at + 1], e.size()) == 0,
              "frame " + std::to_string(frames.size()) + ": the file's CRC isn't ours");
        frames.push_back(f);
        at += 5 + n + 2;
    }
    check(at == file.size(), "the update file has trailing bytes");
    return frames;
}

// ---- the board ----

struct Board
{
    Flash flash;
    fw_update* u = new fw_update;
    fw_rx rx{};
    std::vector<uint8_t> rxBuf = std::vector<uint8_t>(FW_FRAME_MAX);
    int answer = -1;                // the last answer's status (-1: none since the last write)
    int answerNumber = -1;

    Board()
    {
        const fw_flash ops = flash.ops();
        fw_update_init(u, &ops, AREA_BASE, AREA_LIMIT);
        rx.buf = rxBuf.data();
        rx.state = FW_RX_IDLE;
    }
    ~Board() { delete u; }

    // a SID write: any write hides the answer (as showId)
    void write(int reg, uint8_t v)
    {
        answer = -1;
        if (fw_rx_write(&rx, reg, v))
        {
            // core 1 at once (on the board: later, BUSY meanwhile)
            answer = fw_update_frame(u, rx.kind, rx.buf, fw_frame_length(&rx));
            answerNumber = rx.buf[0];
            fw_rx_release(&rx);
        }
    }
};

enum Fault { NONE, DROP, EXTRA, CHANGE, LOSE_ANSWER };

// one frame onto the bus, maybe with a fault; the answer the C64 reads (-1: none)
int send(Board& b, const Frame& f, Fault fault = NONE, size_t where = 0)
{
    const std::vector<uint8_t> bytes = encode(f);
    b.write(0x1e, f.kind);
    for (size_t i = 0; i < bytes.size(); i++)
    {
        if (fault == DROP && i == where % bytes.size())
            continue;
        uint8_t v = bytes[i];
        if (fault == CHANGE && i == where % bytes.size())
            v ^= 0x04;
        b.write(0x1d, v);
        if (fault == EXTRA && i == where % bytes.size())
            b.write(0x1d, 0x5a);
    }
    if (fault == LOSE_ANSWER)
        return -1;
    if (b.answer >= 0 && b.answerNumber != (f.number & 0xff))
        return -2;
    return b.answer;
}

// picoflash's loop: each frame until it's OK (or DONE), at most 'tries' times
int sendAll(Board& b, const std::vector<Frame>& frames, std::mt19937* rng = nullptr,
            int faultPercent = 0, int* resends = nullptr)
{
    int last = -1;
    for (const Frame& f : frames)
    {
        for (int tries = 0;; tries++)
        {
            Fault fault = NONE;
            if (rng && int((*rng)() % 100) < faultPercent)
                fault = Fault(1 + (*rng)() % 4);
            last = send(b, f, fault, rng ? (*rng)() : 0);
            if (last == FW_ST_OK || last == FW_ST_DONE)
                break;
            // no answer, or another frame's (a changed number): as a CRC error, again
            if (last != -1 && last != -2 && last != FW_ST_CRC)
                return last;        // fatal
            if (resends)
                (*resends)++;
            if (tries > 50)
                return -3;
        }
    }
    return last;
}

bool imageIn(const Board& b, const std::vector<uint8_t>& image, const std::string& what)
{
    bool ok = std::memcmp(&b.flash.mem[AREA_BASE], image.data(), image.size()) == 0;
    const uint32_t end = (uint32_t(image.size()) + FW_SECTOR - 1) & ~(FW_SECTOR - 1);
    for (uint32_t i = uint32_t(image.size()); i < end; i++)
        ok &= b.flash.mem[AREA_BASE + i] == 0xff;
    for (uint32_t i = 0; i < AREA_BASE; i++)
        ok &= b.flash.mem[i] == 0xff;
    for (uint32_t i = AREA_BASE + end; i < FLASH_SIZE; i++)
        ok &= b.flash.mem[i] == 0xff;
    check(ok, what + ": the flash isn't the image");
    check(!b.flash.outside, what + ": the flash was touched outside the area");
    return ok;
}

Frame header(uint32_t length, uint32_t crc)
{
    Frame f{ FW_KIND_HEADER, 0, std::vector<uint8_t>(FW_HEADER_SIZE) };
    const uint32_t v[4] = { FW_MAGIC, FW_FORMAT, length, crc };
    std::memcpy(&f.data[0], &v[0], 4);
    f.data[4] = uint8_t(v[1]);
    std::memcpy(&f.data[8], &v[2], 4);
    std::memcpy(&f.data[12], &v[3], 4);
    std::memcpy(&f.data[16], "test", 4);
    return f;
}

std::string hex(int v)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02x", v & 0xff);
    return v < 0 ? std::to_string(v) : std::string("$") + b;
}

} // namespace

// picoflash's writes from a VICE dump ("<cycles> <register> <value>" a line)
int checkDump(const char* path, const std::vector<uint8_t>& image, bool sid2)
{
    FILE* f = std::fopen(path, "r");
    if (!f)
    {
        std::printf("can't read %s\n", path);
        return 2;
    }
    sidconfig cfg;
    sc_init(&cfg, 36);
    Board b;
    bool updateMode = false, rebooted = false, muted = false;
    int frames = 0, writes = 0, afterReboot = 0;
    std::vector<int> statuses;
    char line[256];
    while (std::fgets(line, sizeof line, f))
    {
        unsigned long delta;
        unsigned reg, value;
        if (std::sscanf(line, "%lu %u %u", &delta, &reg, &value) != 3)
            continue;
        if (sid2)
        {
            if (reg < 0x20 || reg >= 0x40)
            {
                // the first SID gets nothing from picoflash but the scan's mirror writes
                if (reg >= 0x1d && reg < 0x20 && updateMode)
                    check(false, "a write to the first SID in update mode");
                continue;
            }
            reg -= 0x20;
        }
        else if (reg >= 0x20)
            continue;
        writes++;
        if (rebooted)
        {
            afterReboot++;
            continue;
        }
        if (!updateMode)
        {
            const int ev = reg >= 0x1d ? sc_write(&cfg, int(reg), uint8_t(value)) : SC_EV_NONE;
            muted |= ev == SC_EV_MUTE;
            updateMode = ev == SC_EV_UPDATE;
            continue;
        }
        if (reg < 0x1d)
            continue;
        if (fw_rx_write(&b.rx, int(reg), uint8_t(value)))
        {
            frames++;
            const uint32_t n = fw_frame_length(&b.rx);
            if (b.rx.kind == FW_KIND_REBOOT)
            {
                check(fw_frame_check(b.rx.kind, b.rx.buf, n) != 0, "the reboot frame's CRC");
                rebooted = true;
            }
            else
                statuses.push_back(fw_update_frame(b.u, b.rx.kind, b.rx.buf, n));
            fw_rx_release(&b.rx);
        }
    }
    std::fclose(f);
    int ok = 0;
    for (size_t i = 0; i + 1 < statuses.size(); i++)
        ok += statuses[i] == FW_ST_OK;
    std::printf("dump: %d SID writes, update mode %s, %d frames, %d OK, last %s, reboot %s, "
                "%u frames dropped\n", writes, updateMode ? "on" : "never", frames, ok,
                statuses.empty() ? "-" : hex(statuses.back()).c_str(), rebooted ? "sent" : "missing",
                b.rx.dropped);
    check(muted, "the mute before the update");
    check(updateMode, "the update command");
    check(!statuses.empty() && statuses.back() == FW_ST_DONE, "the end: DONE");
    check(ok == int(statuses.size()) - 1, "every frame before the end OK");
    check(rebooted, "the reboot frame");
    check(afterReboot == 0, "SID writes after the reboot frame");
    imageIn(b, image, "dump");
    return 0;
}

// The image as mkupdate.py puts it in the file: the TBYB flag set in its IMAGE_DEF (the one
// block in the first 4 KB, starting with the IMAGE_TYPE item). Empty if it isn't there.
std::vector<uint8_t> markTbyb(std::vector<uint8_t> image)
{
    int found = 0;
    size_t at = 0;
    for (size_t i = 0; i + 8 <= image.size() && i < 4096; i += 4)
        if (image[i] == 0xd3 && image[i + 1] == 0xde && image[i + 2] == 0xff && image[i + 3] == 0xff)
        {
            found++;
            at = i + 4;
        }
    if (found != 1 || image[at] != 0x42 || image[at + 1] != 1 || (image[at + 2] & 0x0f) != 1)
        return {};
    image[at + 3] |= 0x80;          // PICOBIN_IMAGE_TYPE_EXE_TBYB_BITS (0x8000), high byte
    return image;
}

int main(int argc, char** argv)
{
    if ((argc == 4 || argc == 5) && std::strcmp(argv[1], "--dump") == 0)
    {
        const std::vector<uint8_t> image = markTbyb(readFile(argv[3]));
        if (image.empty())
        {
            std::printf("can't read the image, or it has no IMAGE_DEF to mark\n");
            return 2;
        }
        const int r = checkDump(argv[2], image, argc == 5 && std::strcmp(argv[4], "sid2") == 0);
        std::printf(failures ? "fwcheck: %d FAILED\n" : "fwcheck: all ok\n", failures);
        return r ? r : failures ? 1 : 0;
    }
    if (argc != 3)
    {
        std::printf("usage: fwcheck <picosid.upd> <picosid.bin> | --dump <sid dump> <picosid.bin>\n");
        return 2;
    }
    const std::vector<uint8_t> file = readFile(argv[1]);
    const std::vector<uint8_t> image = markTbyb(readFile(argv[2]));
    if (file.empty() || image.empty())
    {
        std::printf("can't read the files (or the image has no IMAGE_DEF to mark)\n");
        return 2;
    }
    const std::vector<Frame> frames = parse(file);
    check(frames.size() >= 3 && frames.front().kind == 'H' && frames.back().kind == 'E',
          "the update file's frames");
    const size_t dataFrames = frames.size() - 2;
    std::printf("fwcheck: %zu bytes, %zu data frames, image %zu bytes\n", file.size(), dataFrames,
                image.size());
    const uint32_t imageCrc = fw_crc32(0, image.data(), image.size());
    {
        uint32_t want;
        std::memcpy(&want, &frames[0].data[12], 4);
        check(want == imageCrc, "the header's CRC-32 isn't the image's (or ours isn't zlib's)");
    }

    // a clean update
    {
        Board b;
        const int st = sendAll(b, frames);
        check(st == FW_ST_DONE, "clean: " + hex(st));
        imageIn(b, image, "clean");
        std::printf("clean: %s, %u sectors written\n", st == FW_ST_DONE ? "DONE" : "failed",
                    b.flash.programs);
        // the end again (its answer was lost): DONE again, nothing written
        const uint32_t p = b.flash.programs;
        check(send(b, frames.back()) == FW_ST_DONE && b.flash.programs == p, "the end twice");
    }

    // each bus fault once, on a data frame in the middle
    const size_t mid = 1 + dataFrames / 2;
    for (int fault = DROP; fault <= LOSE_ANSWER; fault++)
        for (size_t where : { size_t(0), size_t(3), size_t(4), size_t(200), size_t(100000) })
        {
            Board b;
            int st = FW_ST_OK;
            for (size_t i = 0; i < frames.size() && (st == FW_ST_OK || st == FW_ST_DONE); i++)
            {
                if (i == mid)
                {
                    const int a = send(b, frames[i], Fault(fault), where);
                    if (fault == LOSE_ANSWER)
                        check(a == -1, "a lost answer");
                    else
                        // -2: the CRC error's answer carries the changed number
                        check(a == -1 || a == -2 || a == FW_ST_CRC,
                              "fault " + std::to_string(fault) + ": " + hex(a));
                }
                st = send(b, frames[i]);
            }
            const std::string what = "fault " + std::to_string(fault) + " at " + std::to_string(where);
            check(st == FW_ST_DONE, what + ": " + hex(st));
            imageIn(b, image, what);
        }

    // out of order: the next but one (nothing changes), then on as normal
    {
        Board b;
        check(send(b, frames[1]) == FW_ST_NO_HEADER, "data before a header");
        check(send(b, frames[0]) == FW_ST_OK, "the header");
        check(send(b, frames[2]) == FW_ST_ORDER, "a frame ahead");
        check(send(b, frames.back()) == FW_ST_ORDER, "the end ahead");
        std::vector<Frame> rest(frames.begin() + 1, frames.end());
        check(sendAll(b, rest) == FW_ST_DONE, "after the order errors");
        imageIn(b, image, "order");
    }

    // a new header half-way: starts over
    {
        Board b;
        std::vector<Frame> half(frames.begin(), frames.begin() + 1 + dataFrames / 2);
        check(sendAll(b, half) == FW_ST_OK, "the first half");
        check(sendAll(b, frames) == FW_ST_DONE, "started over");
        imageIn(b, image, "started over");
    }

    // bad images
    {
        Board b;
        check(send(b, header(AREA_LIMIT - AREA_BASE + 1, imageCrc)) == FW_ST_HEADER, "too big");
        check(send(b, frames[1]) == FW_ST_NO_HEADER, "data after a bad header");
        Frame h = frames[0];
        h.data[0] ^= 1;
        check(send(b, h) == FW_ST_HEADER, "a wrong magic");
        check(send(b, Frame{ FW_KIND_HEADER, 0, std::vector<uint8_t>(8) }) == FW_ST_HEADER,
              "a short header");
        check(send(b, Frame{ 'X', 0, {} }) == FW_ST_KIND, "an unknown kind");
    }
    {
        Board b;
        std::vector<Frame> f = frames;
        f[0] = header(uint32_t(image.size()), imageCrc ^ 1);
        check(sendAll(b, f) == FW_ST_VERIFY, "a wrong CRC-32");
        check(send(b, frames[1]) == FW_ST_ORDER, "data after the end");
    }
    {
        Board b;
        std::vector<Frame> f = frames;
        f[0] = header(uint32_t(image.size()) + 1, imageCrc);
        check(sendAll(b, f) == FW_ST_VERIFY, "a wrong length");
    }
    {
        Board b;
        std::vector<Frame> f = frames;
        f[0] = header(uint32_t(image.size()) - 1, imageCrc);
        check(sendAll(b, f) == FW_ST_INFLATE, "more than the header's length");
    }
    {
        // the stream cut short: the end after one data frame less
        Board b;
        std::vector<Frame> f(frames.begin(), frames.end() - 2);
        f.push_back(Frame{ FW_KIND_END, uint16_t(dataFrames - 1), {} });
        check(sendAll(b, f) == FW_ST_INFLATE, "a stream cut short");
    }
    {
        // a broken stream (with a good frame CRC): inflate fails, or the CRC-32 at the end
        int broken = 0;
        for (size_t i = 1; i <= dataFrames; i++)
        {
            Board b;
            std::vector<Frame> f = frames;
            f[i].data[f[i].data.size() / 3] ^= 0x81;
            const int st = sendAll(b, f);
            broken += st == FW_ST_INFLATE || st == FW_ST_VERIFY;
            check(st != FW_ST_DONE && st != FW_ST_OK, "a broken stream in frame " +
                  std::to_string(i) + ": " + hex(st));
            // and again from the header: everything right this time
            check(sendAll(b, frames) == FW_ST_DONE, "a good update after a broken one");
            imageIn(b, image, "after a broken stream");
        }
        std::printf("broken streams: %d of %zu caught\n", broken, dataFrames);
    }

    // flash faults
    {
        Board b;
        b.flash.failProgramAt = int(AREA_BASE + 5 * FW_SECTOR);
        check(sendAll(b, frames) == FW_ST_FLASH, "a sector that doesn't program");
        check(send(b, frames[2]) == FW_ST_FLASH, "after a flash error");
        check(sendAll(b, frames) == FW_ST_DONE, "again after a flash error");
        imageIn(b, image, "after a flash error");
    }
    {
        Board b;
        b.flash.flipReadAt = int(AREA_BASE + 3 * FW_SECTOR + 77);
        check(sendAll(b, frames) == FW_ST_FLASH, "a bit read back wrong");
    }

    // random faults on every frame (a quarter of the sends)
    {
        int done = 0, resends = 0;
        const int seeds = 200;
        for (int seed = 1; seed <= seeds; seed++)
        {
            Board b;
            std::mt19937 rng(seed);
            const int st = sendAll(b, frames, &rng, 25, &resends);
            if (st == FW_ST_DONE && imageIn(b, image, "seed " + std::to_string(seed)))
                done++;
            else
                check(false, "seed " + std::to_string(seed) + ": " + hex(st));
        }
        std::printf("random faults: %d of %d updates right, %d frames sent again\n", done, seeds,
                    resends);
    }

    std::printf(failures ? "fwcheck: %d FAILED\n" : "fwcheck: all ok\n", failures);
    return failures ? 1 : 0;
}
