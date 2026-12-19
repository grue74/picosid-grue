# picosid-grue

A port of [residfp-grue](https://github.com/grue74/residfp-grue) to the **PD-SID**
platform: alternative firmware for the PD-SID, an RP2354-based SID replacement for the
Commodore 64. It runs a reduced version of residfp-grue's 6581/8580 model on the board
itself, filter distortion included, with **36 chip profiles**: measured real chips, each a
filter of its own.

**No paddle support:** the POT X/Y registers ($D419/$D41A) don't read paddles or a 1351
mouse. Use the original firmware for those.

Free software under the GNU GPL v2 or later (see `COPYING`), as residfp is.

## What it does

- **Voices:** residfp's voices (waveforms, combined waveforms, envelopes, ring modulation,
  sync): they sound identical to residfp.
- **Filter:** residfp-grue's 6581 filter (with its distortion) and its 8580 filter, in
  fixed point at a quarter of the SID clock, built on the board from the chosen profile.
- **Profiles:** 25 6581 and 11 8580 profiles (averages included), each classed light / mid / dark by
  its filter's brightness. Choose one from the C64 with `picoconf.prg`; the board keeps it
  in flash.
- **Audio:** PWM on the board's output, paced by the C64's own clock.

The PD-SID's original firmware isn't open; this project shares none of its code. Learning
its pinout and timing was all that was needed.

## Status

Plays on a real C64 (tested in an Ultimate 64 Elite-II's socket and a C128). The paddles
(POT lines) work. The firmware updates from the C64 (from 0.3). Open work: the 1541 Ultimate menu support (a spec exists), and checks against more real
chip recordings. See [docs/next-steps.md](docs/next-steps.md).

## Using it

1. **Install (once, over USB):** hold the PD-SID's BOOT button while connecting USB, and
   copy `blank-b.uf2`, `pt.uf2` and `picosid.uf2` to the drive that appears, one at a time
   (the board restarts after each). After that, updates come from the C64
   (`picoflash.d64`), nothing else needed. Keep a copy of the original firmware if you
   want to go back. The details: [docs/updating.md](docs/updating.md).
2. **Choose a profile:** load and run `picoconf.prg` on the C64. CRSR up/down, RETURN uses
   the profile (the sound stops for ~1 s while the board builds it), S saves it as the
   power-on default. The manual: [docs/picoconf.md](docs/picoconf.md).
3. Or from BASIC (profile 14 here):
   ```basic
   10 FOR I=1 TO 4: READ K: POKE 54303,K: NEXT
   20 POKE 54302,1: POKE 54301,14
   30 DATA 103,114,117,101
   ```

The protocol, the profile list and its classes: [docs/config-protocol.md](docs/config-protocol.md).

## Building

The firmware needs the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk)
(2.x), the Arm GNU toolchain (`arm-none-eabi-gcc`), CMake and Ninja:

```sh
export PICO_SDK_PATH=/path/to/pico-sdk
cd firmware/picosid
cmake -S . -B build -G Ninja
ninja -C build            # -> build/picosid.uf2
```

That is the development build, with the diagnostics (the console's self-test, the PC
reference profile). Releases are the players' build: `-DPICOSID_LEAN=ON`.

The SDK fetches and builds `picotool` the first time unless one is installed. The generated
sources the firmware needs (the profile tables, the self-test dump and its hashes) are in
`firmware/picosid/gen`; the host tools regenerate them.

- `firmware/picosid`: the firmware.
- `firmware/host`: PC tools: the reference renders, the checks against residfp, and the
  generators for the firmware's tables and self-test data (`pfexport`, `pfbuild`,
  `pipecheck`; see the comment at the top of `firmware/picosid/CMakeLists.txt`).
- `firmware/tools`: `picoconf.asm` and `picoflash.asm` (64tass), `mkupdate.py` (the update
  files), `ptuf2.py` (the slot layout's UF2s), `d64.py`, `profileclass.py`, test programs.
- `residfp/`: the copy of residfp-grue the firmware and the tools build from.

## Documentation

- [docs/updating.md](docs/updating.md): updating the firmware, from a PC or from the C64.
- [docs/picoconf.md](docs/picoconf.md): the config tool's manual.
- [docs/firmware-update.md](docs/firmware-update.md): how the update works (slots, protocol, tests).
- [docs/config-protocol.md](docs/config-protocol.md): the configuration protocol (the C64 side).
- [docs/pd-sid-hardware.md](docs/pd-sid-hardware.md): the board: pins, bus timing, audio.
- [docs/notes.md](docs/notes.md), [docs/next-steps.md](docs/next-steps.md): the work log.

## Credits

The chip profiles come from recordings of real SID chips. Thanks to **Trurl** and **Rixa**
for the hard work of recording their SIDs, which became most of the profiles here (each
profile carries the name of whoever recorded the chip), and to grue for the rest.

residfp: Dag Lem, Antti Lankila, Leandro Nini and others (see `residfp/AUTHORS`).

## Record your SID

Every SID sounds different, mostly because of its filter. Among the 6581 profiles here, the
low-pass filter's brightness ranges from about 200 Hz to 2500 Hz: the same tune can sound
muffled on one chip and harsh on another. The 8580s differ less, but they still differ.
Nobody knows yet how the filter's character follows a chip's revision, factory and
production week. Each recording is one more measured chip: a profile of its own, a better
average, and a better picture of the spread.

Record it with the [SID chip test program](https://voidhole.com/~grue/sidtest/)
([how to record](https://voidhole.com/~grue/sidtest/record.html)) and
[upload the recording](https://voidhole.com/~grue/sidtest/upload.html).

**Send all the chip's markings, from the top and the bottom.**
- **The top:** the type and revision (6581, 6581R3, 6581R4AR, 8580R5) and the date code
  (week and year, e.g. 3488 = week 34 of 1988).
- **The bottom:** the country and factory marks, and any other numbers there.
- A photo of both sides is best.

The markings tie the sound to a production batch. With enough chips, they could show which
profile a given chip is likely closest to, so an owner could choose by the chip they have.
A recording without its markings is still useful, but much less so.
