# Updating picosid from the C64 (design, draft 1)

Goal: a new firmware from a .prg, with the board inside a closed C64/C128 (no USB). A failed
or broken update must leave the old firmware running.

## The goal: the updater and the firmware on one .d64 side

A side holds ~165 KB. The image today is 450 KB; most of it is diagnostics:

| Part | Size |
|---|---|
| `pfParamsWords`: the PC's reference build of one profile (the "identical to the PC's build" check, a fallback) | 181 KB |
| `benchDump`: the console self-test's data ('t') | 85 KB |
| `pfOscDAC`: the reference's voice DAC | 16 KB |
| the rest: code and tables | 169 KB |

So the update image is a **lean build** without them (a build option; `rateDiv` becomes a
constant), packed with **deflate** (raw, 32 KB window): ~111 KB (xz would give ~97 KB, but
its decoder is bigger). The full build with the diagnostics stays for USB on the desk.

- The image is a file on the same disk, read with the KERNAL (OPEN/CHKIN/CHRIN): any
  C64/C128 with a 1541 (or a U2+ disk mount, JiffyDOS), no Ultimate command interface
  needed, and nothing in the $DExx/$DFxx area (the IDE64).
- The board inflates as the blocks come (tinfl: a 32 KB window and ~11 KB of state, from
  the synthesis' RAM: the sound is off during an update) and writes 4 KB flash sectors.
  The blocks on the bus carry the packed data, each with its checksum, as below.
- The boot ROM checks the image's hash (`pico_hash_binary`) before it runs it.

## The idea

- The RP2354's 2 MB flash gets a **partition table** with two firmware slots, **A** and
  **B** (the boot ROM's A/B pair). The running firmware writes the new image into the other
  slot; nothing in the running slot is touched.
- The C64 sends the image over the SID bus: writes to $D41D-$D41F, in 4 KB blocks, each
  acknowledged by the board (the CPU reads the answer back, as picoconf does). The board
  writes each block to flash and checks it.
- Then the board reboots into the new slot with the boot ROM's **flash update boot**. The
  image is built **try before you buy** (TBYB): the boot ROM runs it once, and it stays only
  when it confirms itself (`rom_explicit_buy`). picosid confirms only when the **C64 tool**
  tells it to, after the reboot: so the new firmware has proved it can hear the bus, which
  the next update needs. No confirmation within ~15 s, a crash or a hang (the firmware's
  own 2 s watchdog): the board restarts, and the boot ROM starts the old slot again.

## The flash

| Range | What |
|---|---|
| 0x000000-0x001FFF | partition table (the boot ROM finds it there) |
| 0x002000-0x0FEFFF | slot A, 1012 KB |
| 0x0FF000-0x1FBFFF | slot B, 1012 KB (B of the pair A/B) |
| 0x1FC000-0x1FDFFF | free |
| 0x1FE000-0x1FEFFF | the settings log (as now: raw flash offset) |
| 0x1FF000-0x1FFFFF | left alone (the original firmware's settings may be there) |

The image is 450 KB (`picosid.bin`). It's linked at 0x10000000 as now: the boot ROM maps the
booted slot there (address translation). Two things change with that:

- **Reading the settings:** `XIP_NOCACHE_NOALLOC_BASE + SETTINGS_OFFSET` is translated into
  the slot, so it no longer reaches the settings sector. The settings are read through the
  boot ROM's flash read (`rom_flash_op`) instead, or the window outside the slot. Writing
  (`flash_range_program/erase`) takes raw offsets and stays as it is.
- **Versions:** each image carries a version (a build counter); the boot ROM picks the newer
  of two valid slots, so the confirmed new image stays the one that boots.

## The bus protocol

Command $0E with $55 (with the key, as every command) enters update mode: the sound stops
for good, and the board answers READY when its buffers are set. From then on $D41D-$D41F
carry frames until the board reboots (`firmware/core/fwupdate.h`, the contract):

- A write to **$D41E** starts a frame; the value is its kind. The frame's bytes follow on
  **$D41D**: the number (2 bytes, low first), the data's length (2 bytes, 0-4096), the data,
  a CRC-16/CCITT-FALSE (2 bytes, low first) of the kind, number, length and data. Every
  $D41E write starts over, so a lost or extra byte costs only that frame.
- Kinds: `H` 0 the header (magic "PSFW", format 1, the image's length and CRC-32, a version
  text; a header always starts over), `D` 0..n-1 the packed image (one raw deflate stream,
  in order), `E` n the end, `R` reboot now.
- The board answers on $D41D-$D41F: `U` ($55), the frame number's low byte, a status
  $A0-$AF (BUSY at once, then the result): READY $A0, BUSY $A1, OK $A2, CRC error $A3 (send
  it again), order $A4, bad header $A5, broken stream $A6, flash error $A7, verify error
  $A8, no header $A9, DONE $AA, unknown kind $AB. A stale bus value reads the same in all
  three registers, so it can't pass for an answer. Any write hides the answer.
- A frame the board already took (its answer was lost) is answered OK again, not used twice.
- The board inflates each data frame into a 32 KB window and writes every full 4 KB sector
  (erase, program, read back and compare). At the end it writes the last sector, reads the
  whole image back and checks the header's CRC-32: DONE.
- Ways out, all a reboot: the `R` frame, a C64 reset, 60 s without a frame, a core 0 hang
  (the watchdog).

Where the work runs: core 0 collects a frame (`core/fwrecv.c`, in RAM); core 1 checks,
inflates and writes (`core/fwupdate.c` and `core/tinfl.c`, miniz's inflate: in flash,
libfwupdate.a, run between flash operations); the buffers (~52 KB) take the place of the
profile's tables. `tools/mkupdate.py` makes the file of frames; `host/fwcheck` runs it
through the receiver on the PC with faults on the bus and in the flash.

**First stage (now):** no partition table. The image goes to a staging area,
0x0FF000-0x1FBFFF, above our own (which ends below 0x80000); the board checks it in place
and boots what it booted before. That tests the bus, the inflater and the flash writes with
nothing at stake. The A/B slots and the boot into the new image come after.

## The C64 side: picoflash.prg

`firmware/tools/picoflash.asm`; the disk: picoflash.prg (`PICOFLASH`) and the update file
(`PICOSID.UPD`, from `tools/mkupdate.py`: 462 blocks for today's lean image).

- Finds the boards: identify at every 32 bytes of $D400-$D7FF (on a C128 not $D600-$D6FF,
  its 80-column chip, there in C64 mode too). A board answers at all its mirrors; a base
  whose answer goes away when a board found already is written to is that board again.
  More than one board: the user picks. Every register access is moved to the chosen base
  (the accesses' operands are listed by a macro and patched). $DE00/$DF00 aren't probed
  (the IDE64 is there).
- Reads the update file with the KERNAL from the drive it was loaded from, a frame at a
  time, and sends each frame as it comes (a stock 1541: about 5 minutes in all, VICE).
  On a C128 it runs at 1 MHz.
- The screen: the frame count and the retries, a 40-column bar, and a status line
  (reading the disk with a dot every 256 bytes, sending, the board writing).
- Tested in VICE: the test build (`-D NO_BOARD=1`) takes every frame as answered; VICE's
  SID dump of the run goes through the board's receiver on the PC (`fwcheck --dump`):
  DONE, the exact image, then the reboot frame.
- Shows the board's version, asks Y/N, sends the blocks with a progress bar, waits for the
  reboot, identifies the board again, sends the confirm, shows the new version.

## The first install (USB, once, before the board goes in for good)

1. `picotool partition create pt.json pt.uf2`, then load the partition table and the
   firmware into slot A with picotool, over USB (BOOTSEL).
2. The settings stay where they are.
3. From then on, updates come from the C64. USB still works too (the boot ROM puts a
   dropped UF2 into the free slot).

## Before the case is closed

The receiver can only be installed over USB, so it must be proven while USB is still
reachable: a whole update driven from the C64 into the other slot; a block with a wrong CRC
(sent again); an unconfirmed image (the board must go back to the old slot by itself: the
firmware feeds its own watchdog, so the ~15 s fallback is a reboot the new firmware does
itself when no confirm comes).

Also to check before the partition table goes on:

- **Restoring the original PD-SID firmware** (for the restore-only backup): with a
  partition table, a dropped UF2 may land in a slot instead of at 0x0. The likely way back:
  BOOTSEL, `picotool erase` (the whole flash), then the original .uf2. Test it.
- **Where a dropped UF2 goes:** `picotool partition info -m rp2350-arm-s`, not assumed.
- **The image source with the IDE64 cartridge on:** the Ultimate's command interface sits
  at $DF1C-$DF1F, the IDE64 in the $DExx/$DFxx area too: check they don't collide.


## Risks to check on the board

- The boot ROM's choice between A and B, and the flash update boot, on this chip (A2 or A4
  stepping: `picotool info`).
- The firmware's 2 s watchdog with a TBYB image (it replaces the boot ROM's 16.7 s one;
  either way an unconfirmed image isn't booted again).
- Address translation and the read-only data that stays in flash (`.rodata`, 340 KB):
  reads during a flash erase/program would stall: the update path must not touch it.
