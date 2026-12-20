// configcheck: the configuration protocol (core/sidconfig.c) and the settings log
// (core/settingslog.c) on the PC.
//
//   configcheck <dump files...>
//
// - The protocol: commands as docs/config-protocol.md gives them, and what must not run.
// - The dumps: every SID write of real tunes through the protocol: nothing may run.
// - Random writes to $D41D-$D41F: how often a command runs by chance.
// - The log on a simulated flash (programming only clears bits): saves, power loss in the
//   middle of a save, a full sector.
//
// Copyright 2026 Jarkko Lehti. GPL v2 or later.

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "dumpfile.h"
#include "settingslog.h"
#include "sidconfig.h"

namespace
{

int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what);
        failures++;
    }
}

int send(sidconfig& c, uint8_t cmd, uint8_t value)
{
    const uint8_t key[4] = { 0x67, 0x72, 0x75, 0x65 };
    for (uint8_t k : key)
        sc_write(&c, SC_REG_KEY, k);
    sc_write(&c, SC_REG_COMMAND, cmd);
    return sc_write(&c, SC_REG_VALUE, value);
}

void protocol()
{
    sidconfig c;
    sc_init(&c, 8);
    check(send(c, SC_CMD_PROFILE, 3) == SC_EV_PROFILE && c.s.profile == 3, "profile 3");
    check(send(c, SC_CMD_PROFILE, 8) == SC_EV_NONE && c.s.profile == 3, "profile out of range");
    check(send(c, SC_CMD_SAVE, 0) == SC_EV_NONE, "save without magic");
    check(send(c, SC_CMD_SAVE, SC_SAVE_MAGIC) == SC_EV_SAVE, "save");
    check(send(c, SC_CMD_SAMPLE_LEVEL, 20) == SC_EV_SAMPLE_LEVEL && c.s.sampleLevel == 20, "sample level");
    check(send(c, SC_CMD_POT_MODE_Y, 3) == SC_EV_POT && c.s.potMode[1] == 3, "pot mode y");
    check(send(c, SC_CMD_POT_MODE_X, 4) == SC_EV_NONE && c.s.potMode[0] == 0, "pot mode out of range");
    check(send(c, SC_CMD_POT_RAW, 1) == SC_EV_POT && c.potRaw == 1, "raw readout");
    // calibration: Y max = 0x1234 (low byte first, applies with the high byte)
    check(send(c, 0x16, 0x34) == SC_EV_NONE, "cal low byte alone");
    check(send(c, 0x17, 0x12) == SC_EV_POT && c.s.cal[1][1] == 0x1234, "cal Y max");
    check(send(c, 0x10, 0x01) == SC_EV_NONE && send(c, 0x11, 0x02) == SC_EV_POT && c.s.cal[0][0] == 0x0201,
          "cal X min");
    check(send(c, SC_CMD_DEFAULTS, 0) == SC_EV_NONE, "defaults without magic");
    check(send(c, SC_CMD_DEFAULTS, SC_DEFAULTS_MAGIC) == SC_EV_DEFAULTS && c.s.profile == 0 &&
          c.s.cal[1][1] == 0xffff && c.potRaw == 0, "defaults");
    check(send(c, 0x42, 1) == SC_EV_NONE, "unknown command");
    check(send(c, SC_CMD_MUTE, 1) == SC_EV_MUTE, "mute");
    check(send(c, SC_CMD_MUTE, 0) == SC_EV_UNMUTE, "unmute");
    check(send(c, SC_CMD_MUTE, 2) == SC_EV_NONE, "mute out of range");
    check(send(c, SC_CMD_UPDATE, SC_UPDATE_MAGIC) == SC_EV_UPDATE, "update mode");
    check(send(c, SC_CMD_UPDATE, 0x54) == SC_EV_NONE, "update mode: a wrong value");
    check(send(c, SC_CMD_CONFIRM, SC_CONFIRM_MAGIC) == SC_EV_CONFIRM, "confirm");
    check(send(c, SC_CMD_CONFIRM, SC_UPDATE_MAGIC) == SC_EV_NONE, "confirm: a wrong value");
    // command $08: show a setting
    send(c, SC_CMD_PROFILE, 7);
    send(c, 0x14, 0x34);
    send(c, 0x15, 0x12);
    check(send(c, SC_CMD_SHOW, SC_SHOW_PROFILE) == SC_EV_SHOW && c.showItem == SC_SHOW_PROFILE &&
          sc_show_value(&c, SC_SHOW_PROFILE) == 7, "show the profile");
    check(sc_show_value(&c, SC_SHOW_CAL_FIRST + 4) == 0x34 && sc_show_value(&c, SC_SHOW_CAL_FIRST + 5) == 0x12,
          "show Y min");
    check(sc_show_value(&c, SC_SHOW_PROFILE_COUNT) == 8, "show the profile count");
    check(send(c, SC_CMD_SHOW, SC_SHOW_ITEMS) == SC_EV_NONE, "show an unknown item");

    // locks after each command
    send(c, SC_CMD_PROFILE, 2);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    check(sc_write(&c, SC_REG_VALUE, 5) == SC_EV_NONE && c.s.profile == 2, "locked after a command");
    // a wrong key byte, a restart with 'g', other registers in between
    sc_write(&c, SC_REG_KEY, 0x67);
    sc_write(&c, SC_REG_KEY, 0x67);
    sc_write(&c, SC_REG_KEY, 0x72);
    sc_write(&c, 0x04, 0x41);
    sc_write(&c, SC_REG_KEY, 0x75);
    sc_write(&c, SC_REG_KEY, 0x65);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    check(sc_write(&c, SC_REG_VALUE, 6) == SC_EV_PROFILE && c.s.profile == 6, "key restart, writes between");
    // a value before the command locks
    for (uint8_t k : { 0x67, 0x72, 0x75, 0x65 })
        sc_write(&c, SC_REG_KEY, k);
    sc_write(&c, SC_REG_VALUE, 1);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    check(sc_write(&c, SC_REG_VALUE, 1) == SC_EV_NONE && c.s.profile == 6, "value before command");
    // two commands lock
    for (uint8_t k : { 0x67, 0x72, 0x75, 0x65 })
        sc_write(&c, SC_REG_KEY, k);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    check(sc_write(&c, SC_REG_VALUE, 1) == SC_EV_NONE && c.s.profile == 6, "two commands");
    // clearing the SID ($00-$1F ascending, 0) after an unlock runs nothing
    for (uint8_t k : { 0x67, 0x72, 0x75, 0x65 })
        sc_write(&c, SC_REG_KEY, k);
    int ev = 0;
    for (int r = 0; r < 32; r++)
        ev |= sc_write(&c, r, 0);
    check(ev == SC_EV_NONE, "a clear loop after the key");
    // and a descending one
    for (uint8_t k : { 0x67, 0x72, 0x75, 0x65 })
        sc_write(&c, SC_REG_KEY, k);
    ev = 0;
    for (int r = 31; r >= 0; r--)
        ev |= sc_write(&c, r, 0);
    check(ev == SC_EV_NONE, "a descending clear loop after the key");

    // the identify string on $D41D; other registers in between don't matter
    auto id = [&](const char* s, int between) {
        int e = SC_EV_NONE;
        for (const char* p = s; *p; p++)
        {
            if (between >= 0)
                sc_write(&c, between, 0x44);
            e = sc_write(&c, SC_REG_VALUE, static_cast<uint8_t>(*p));
        }
        return e;
    };
    check(id("PICOSID", -1) == SC_EV_PICOSID, "identify");
    check(id("PICOSID", SC_REG_COMMAND) == SC_EV_PICOSID, "identify, $D41E between");
    check(id("PICOSID", 0x04) == SC_EV_PICOSID, "identify, a voice register between");
    check(id("PPICOSID", -1) == SC_EV_PICOSID, "identify after a stray 'P'");
    check(id("PICOSIX", -1) == SC_EV_NONE && id("D", -1) == SC_EV_NONE, "identify, a wrong byte");
    check(id("PICOSIDPICOSID", -1) == SC_EV_PICOSID, "identify twice");
    check(id("picosid", -1) == SC_EV_NONE, "identify is upper case");
    // the identify doesn't run or break a command, nor a command the identify
    for (uint8_t k : { 0x67, 0x72, 0x75, 0x65 })
        sc_write(&c, SC_REG_KEY, k);
    sc_write(&c, SC_REG_COMMAND, SC_CMD_PROFILE);
    check(sc_write(&c, SC_REG_VALUE, 'P') == SC_EV_NONE && c.s.profile == 6, "'P' as a value: no profile");
    check(id("ICOSID", -1) == SC_EV_PICOSID, "a command's value starts the identify");
    check(send(c, SC_CMD_PROFILE, 1) == SC_EV_PROFILE && c.s.profile == 1, "a command after the identify");
    std::printf("protocol: %s\n", failures ? "FAILED" : "ok");
}

void dumps(int argc, char** argv)
{
    for (int i = 0; i < argc; i++)
    {
        std::vector<picosid::Write> w;
        if (!picosid::readDump(argv[i], w))
        {
            std::printf("can't read %s\n", argv[i]);
            failures++;
            continue;
        }
        sidconfig c;
        sc_init(&c, 32);
        size_t high = 0, events = 0;
        for (const auto& x : w)
        {
            if (x.reg >= SC_REG_VALUE)
                high++;
            events += sc_write(&c, x.reg, x.value) != SC_EV_NONE;
        }
        std::printf("%s: %zu writes, %zu to $D41D-$D41F, %zu commands or identifies run\n", argv[i], w.size(),
                    high, events);
        check(events == 0, "a tune ran a command");
    }
}

void fuzz()
{
    std::mt19937 rng(1);
    sidconfig c;
    sc_init(&c, 32);
    const long n = 200000000;
    long events = 0;
    for (long i = 0; i < n; i++)
        events += sc_write(&c, SC_REG_VALUE + static_cast<int>(rng() % 3), static_cast<uint8_t>(rng())) !=
                  SC_EV_NONE;
    std::printf("random writes to $D41D-$D41F: %ld commands or identifies run in %ld writes\n", events, n);
}

struct SimFlash
{
    uint8_t mem[SL_SECTOR];
    int erases = 0, programs = 0;
    long cutAt = -1;                // a power loss after this many programmed bytes
    SimFlash() { std::memset(mem, 0xff, sizeof mem); }
    static void program(void* ctx, uint32_t off, const uint8_t page[SL_PAGE])
    {
        SimFlash* f = static_cast<SimFlash*>(ctx);
        f->programs++;
        for (int i = 0; i < SL_PAGE; i++)
        {
            if (f->cutAt == 0)
                return;
            if (f->cutAt > 0)
                f->cutAt--;
            f->mem[off + i] &= page[i];
        }
    }
    static void erase(void* ctx)
    {
        SimFlash* f = static_cast<SimFlash*>(ctx);
        f->erases++;
        std::memset(f->mem, 0xff, sizeof f->mem);
    }
    sl_flash api() { return { mem, program, erase, this }; }
};

void flashlog()
{
    const int before = failures;
    SimFlash f;
    sl_flash api = f.api();
    sc_settings s, t;
    sc_defaults(&s);
    check(sl_load(&api, &t) == 0, "empty log loads nothing");
    for (int i = 0; i < 40; i++)
    {
        s.profile = static_cast<uint8_t>(i);
        s.cal[1][0] = static_cast<uint16_t>(1000 + i);
        const int r = sl_save(&api, &s);
        check(r == (i > 0 && i % SL_PAGES == 0 ? 2 : 1), "save result");
        check(sl_load(&api, &t) == 1 && t.profile == i && t.cal[1][0] == 1000 + i, "load the last save");
    }
    check(f.erases == 40 / SL_PAGES, "erases when full");
    // power loss in the middle of a save (the record is 23 bytes): the previous settings stay
    for (long cut : { 0L, 1L, 5L, 17L, 19L, 20L, 21L, 22L })
    {
        s.profile = 99;
        f.cutAt = cut;
        sl_save(&api, &s);
        f.cutAt = -1;
        check(sl_load(&api, &t) == 1 && t.profile == 39, "a cut save keeps the previous");
    }
    // the next save after a cut one still works
    s.profile = 7;
    sl_save(&api, &s);
    check(sl_load(&api, &t) == 1 && t.profile == 7, "a save after cut ones");
    // maintenance at power-on: erase only when full
    SimFlash g;
    sl_flash gapi = g.api();
    for (int i = 0; i < SL_PAGES; i++)
        sl_save(&gapi, &s);
    check(sl_maintain(&gapi, &s) == 1 && g.erases == 1, "maintain erases a full sector");
    check(sl_load(&gapi, &t) == 1 && t.profile == 7, "maintain keeps the settings");
    check(sl_maintain(&gapi, &s) == 0, "maintain leaves a sector with room");
    // the models' settings round trip
    s.model = 1;
    s.modelProfile[0] = 13;
    s.modelProfile[1] = 27;
    sl_save(&api, &s);
    s.potTrim = -7;
    sl_save(&api, &s);
    check(sl_load(&api, &t) == 1 && t.model == 1 && t.modelProfile[0] == 13 && t.modelProfile[1] == 27 &&
          t.potTrim == -7, "model, defaults and the paddle trim saved");
    // a version 1 record (before the models) still loads; the model comes from its profile
    SimFlash h;
    sl_flash hapi = h.api();
    uint8_t r[19] = { 'P', 'S', 'e', 't', 1, 28, 255, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0xff, 0xff };
    uint16_t crc = 0xffff;
    for (int i = 0; i < 17; i++)
    {
        crc ^= static_cast<uint16_t>(r[i] << 8);
        for (int k = 0; k < 8; k++)
            crc = static_cast<uint16_t>(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    }
    r[17] = static_cast<uint8_t>(crc);
    r[18] = static_cast<uint8_t>(crc >> 8);
    std::memcpy(h.mem, r, sizeof r);
    sidconfig c;
    sc_init(&c, 36);
    c.first8580 = 25;
    c.defaultProfile = 13;
    c.default8580 = 25;
    c.s.potTrim = 5;
    check(sl_load(&hapi, &c.s) == 1 && c.s.profile == 28 && c.s.model == SC_MODEL_UNSET && c.s.potTrim == 0,
          "a version 1 record loads (no trim)");
    sc_settle(&c);
    check(c.s.model == 1 && c.s.modelProfile[1] == 28 && c.s.modelProfile[0] == 13 && c.s.profile == 28,
          "a version 1 record: the model from its profile");
    std::printf("settings log: %s\n", failures == before ? "ok" : "FAILED");
}

// The models: each has its default profile; the profile command sets the model and its
// default, the model command switches, the default commands take only their own chip's.
void models()
{
    const int before = failures;
    sidconfig c;
    sc_init(&c, 36);
    c.first8580 = 25;
    c.defaultProfile = 13;
    c.default8580 = 25;
    sc_reset(&c);
    check(c.s.model == 0 && c.s.profile == 13 && c.s.modelProfile[0] == 13 && c.s.modelProfile[1] == 25,
          "reset: 6581, the defaults");
    check(send(c, SC_CMD_PROFILE, 30) == SC_EV_PROFILE && c.s.model == 1 && c.s.modelProfile[1] == 30 &&
          c.s.modelProfile[0] == 13 && c.s.profile == 30, "profile: an 8580 one sets the model");
    check(send(c, SC_CMD_MODEL, 0) == SC_EV_PROFILE && c.s.profile == 13 && c.s.model == 0, "model 6581");
    check(send(c, SC_CMD_MODEL, 1) == SC_EV_PROFILE && c.s.profile == 30, "model 8580: its default");
    check(send(c, SC_CMD_MODEL, 2) == SC_EV_NONE && c.s.profile == 30, "model out of range");
    check(send(c, SC_CMD_DEFAULT_6581, 5) == SC_EV_PROFILE && c.s.modelProfile[0] == 5 && c.s.profile == 30,
          "6581 default while an 8580 plays");
    check(send(c, SC_CMD_DEFAULT_6581, 26) == SC_EV_NONE && c.s.modelProfile[0] == 5, "6581 default: no 8580");
    check(send(c, SC_CMD_DEFAULT_8580, 3) == SC_EV_NONE && c.s.modelProfile[1] == 30, "8580 default: no 6581");
    check(send(c, SC_CMD_DEFAULT_8580, 35) == SC_EV_PROFILE && c.s.profile == 35, "8580 default: the active one");
    check(send(c, SC_CMD_DEFAULT_8580, 36) == SC_EV_NONE, "8580 default out of range");
    check(sc_show_value(&c, SC_SHOW_MODEL) == 1 && sc_show_value(&c, SC_SHOW_DEFAULT_6581) == 5 &&
          sc_show_value(&c, SC_SHOW_DEFAULT_8580) == 35 && sc_show_value(&c, SC_SHOW_FIRST_8580) == 25,
          "show the model and the defaults");
    check(send(c, SC_CMD_DEFAULTS, SC_DEFAULTS_MAGIC) == SC_EV_DEFAULTS && c.s.model == 0 && c.s.profile == 13 &&
          c.s.modelProfile[1] == 25, "defaults: the models too");
    // settle: a bad record made whole
    c.s.model = 1;
    c.s.modelProfile[0] = 30;           // an 8580 profile as the 6581's
    c.s.modelProfile[1] = 200;
    sc_settle(&c);
    check(c.s.modelProfile[0] == 13 && c.s.modelProfile[1] == 25 && c.s.profile == 25, "settle a bad record");
    // 6581s appended after the 8580s (36-38): 6581s, and the 8580s stay 8580s
    {
        sidconfig a;
        sc_init(&a, 39);
        a.first8580 = 25;
        a.end8580 = 36;
        a.defaultProfile = 0;
        a.default8580 = 25;
        sc_reset(&a);
        check(send(a, SC_CMD_PROFILE, 37) == SC_EV_PROFILE && a.s.model == 0 && a.s.modelProfile[0] == 37 &&
              a.s.modelProfile[1] == 25, "an appended 6581 profile: model 6581");
        check(send(a, SC_CMD_DEFAULT_8580, 38) == SC_EV_NONE && a.s.modelProfile[1] == 25,
              "8580 default: not an appended 6581");
        check(send(a, SC_CMD_DEFAULT_6581, 36) == SC_EV_PROFILE && a.s.modelProfile[0] == 36,
              "6581 default: an appended 6581");
        check(send(a, SC_CMD_PROFILE, 30) == SC_EV_PROFILE && a.s.model == 1 && a.s.modelProfile[0] == 36,
              "an 8580 still an 8580");
        a.s.model = SC_MODEL_UNSET;
        a.s.profile = 38;
        sc_settle(&a);
        check(a.s.model == 0 && a.s.profile == 38, "settle: an appended 6581's model");
    }
    // the paddle range trim: -10..+10 as a signed byte
    check(send(c, SC_CMD_POT_TRIM, 3) == SC_EV_POT && c.s.potTrim == 3, "trim +3");
    check(send(c, SC_CMD_POT_TRIM, 0xf6) == SC_EV_POT && c.s.potTrim == -10, "trim -10");
    check(send(c, SC_CMD_POT_TRIM, 11) == SC_EV_NONE && c.s.potTrim == -10, "trim +11 refused");
    check(send(c, SC_CMD_POT_TRIM, 0xf5) == SC_EV_NONE && c.s.potTrim == -10, "trim -11 refused");
    check(sc_show_value(&c, SC_SHOW_POT_TRIM) == 0xf6, "show the trim");
    check(send(c, SC_CMD_DEFAULTS, SC_DEFAULTS_MAGIC) == SC_EV_DEFAULTS && c.s.potTrim == 0, "defaults: no trim");
    c.s.potTrim = 40;
    sc_settle(&c);
    check(c.s.potTrim == 0, "settle a trim out of range");
    // a firmware with no 8580 profiles: the model stays 6581
    sidconfig d;
    sc_init(&d, 8);
    sc_reset(&d);
    check(send(d, SC_CMD_MODEL, 1) == SC_EV_NONE && d.s.model == 0, "no 8580s: no 8580 model");
    std::printf("models: %s\n", failures == before ? "ok" : "FAILED");
}

} // namespace

void pots()
{
    sc_settings s;
    sc_defaults(&s);
    // as a SID: whole cycles, clamped (the defaults' calibration doesn't matter)
    check(sc_pot_value(&s, 0, 0) == 0 && sc_pot_value(&s, 0, 7) == 0 && sc_pot_value(&s, 0, 8) == 1 &&
          sc_pot_value(&s, 0, 255 * 8 + 7) == 255 && sc_pot_value(&s, 0, 0xffff) == 255, "as a SID");
    // calibrated: the ends, clamping outside, the middle, monotonic, both axes apart
    s.potMode[0] = SC_POT_CALIBRATED;
    s.cal[0][0] = 300;
    s.cal[0][1] = 3300;
    check(sc_pot_value(&s, 0, 0) == 0 && sc_pot_value(&s, 0, 300) == 0 && sc_pot_value(&s, 0, 3300) == 255 &&
          sc_pot_value(&s, 0, 0xffff) == 255 && sc_pot_value(&s, 0, 1800) == 128, "calibrated ends");
    bool mono = true, all = true;
    int seen[256] = {};
    for (uint32_t r = 0, last = 0; r <= 0xffff; r++)
    {
        const uint8_t v = sc_pot_value(&s, 0, uint16_t(r));
        mono &= v >= last;
        last = v;
        seen[v]++;
    }
    for (int v = 0; v < 256; v++)
        all &= seen[v] > 0;
    check(mono && all, "calibrated: monotonic, every value reachable");
    check(sc_pot_value(&s, 1, 800) == 100, "the other axis stays as a SID");
    // turned around
    s.cal[0][0] = 3300;
    s.cal[0][1] = 300;
    check(sc_pot_value(&s, 0, 300) == 255 && sc_pot_value(&s, 0, 3300) == 0 && sc_pot_value(&s, 0, 0) == 255,
          "min > max turns it around");
    // degenerate
    s.cal[0][0] = s.cal[0][1] = 1000;
    check(sc_pot_value(&s, 0, 800) == 100, "min == max is as a SID");
    s.cal[0][0] = 1000;
    s.cal[0][1] = 1001;
    check(sc_pot_value(&s, 0, 1000) == 0 && sc_pot_value(&s, 0, 1001) == 255, "a one-step range");
    s.cal[0][0] = 0;
    s.cal[0][1] = 0xffff;
    check(sc_pot_value(&s, 0, 0xffff) == 255 && sc_pot_value(&s, 0, 0) == 0, "the full range (no overflow)");
    // presets
    s.potMode[0] = SC_POT_COMMODORE;
    s.potMode[1] = SC_POT_ATARI;
    check(sc_pot_value(&s, 0, SC_POT_COMMODORE_MAX) == 255 && sc_pot_value(&s, 0, 0) == 0, "Commodore preset");
    check(sc_pot_value(&s, 1, SC_POT_ATARI_MAX) == 255 && sc_pot_value(&s, 1, SC_POT_ATARI_MAX / 2) == 128,
          "Atari preset");
}

int main(int argc, char** argv)
{
    protocol();
    models();
    pots();
    dumps(argc - 1, argv + 1);
    fuzz();
    flashlog();
    std::printf("%s\n", failures ? "FAILED" : "all ok");
    return failures ? 1 : 0;
}
