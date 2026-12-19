# Updating picosid from the C64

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
- The image has no hash (no `pico_hash_binary`). If one is added, it must be made after
  `mkupdate.py` sets the TBYB flag, or the boot ROM rejects the marked image.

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
  the next update needs. No confirmation within 30 s of the restart, a crash or a hang
  (the firmware's own 2 s watchdog): a plain reboot, and the boot ROM starts the old slot
  again (it never picks an unconfirmed image in a normal boot).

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

- **Reading outside the slot:** the boot ROM maps only the booted slot at 0x10000000, as big
  as the slot; a read past it is a bus fault (datasheet 5.1.19). So the firmware maps the
  second 4 MB window (QMI ATRANS1, 0x10400000) to the whole flash from offset 0 at boot, and
  reads the settings and the other slot there (`FLASH_RAW`). Without a partition table the
  same window works. Writing (`flash_range_program/erase`) takes flash offsets, as before.
- **No versions:** the images carry no VERSION item. The boot ROM never picks an image still
  marked try-before-you-buy in a normal boot, and after the confirm the old slot's first
  sector is erased (by the boot ROM, or by the firmware if it didn't), so the confirmed
  image is the only one that boots.
- **The mark:** `mkupdate.py` sets the TBYB flag in the image's IMAGE_DEF (the IMAGE_TYPE
  item at the start of crt0's block) in the update file only. The .uf2 for USB stays
  unmarked: a USB install has no C64 to confirm it.
- **No BOOTSEL fallbacks with the slots:** the firmware's hang, early-crash and "no USB
  after a UF2 copy" fallbacks into BOOTSEL are off when it runs from a partition (a board in
  a closed case must never wait in BOOTSEL). Without a partition table they stay as before.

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
- Update mode refused (the answer instead of READY; every frame gets it until `R`): no
  slots $AC (no partition table: install it over USB once), on trial $AD (this firmware
  isn't confirmed yet: the old slot is the only good image, so nothing is written).
- After the restart: command **$0F with $5A** confirms the firmware on trial. The answer:
  `U`, $0F, DONE $AA (confirmed: it stays), not on trial $AE (the firmware running is the
  old one: the new one didn't start), flash error $A7 (the boot ROM's buy failed), no slots
  $AC.
- A frame the board already took (its answer was lost) is answered OK again, not used twice.
- The board inflates each data frame into a 32 KB window and writes every full 4 KB sector
  (erase, program, read back and compare). At the end it writes the last sector, reads the
  whole image back and checks the header's CRC-32: DONE.
- Ways out, all a reboot: the `R` frame, a C64 reset, 60 s without a frame, a core 0 hang
  (the watchdog). `R` after DONE is the boot ROM's flash update boot into the new slot (on
  trial); every other way is a plain reboot into the firmware the board had.

Where the work runs: core 0 collects a frame (`core/fwrecv.c`, in RAM); core 1 checks,
inflates and writes (`core/fwupdate.c` and `core/tinfl.c`, miniz's inflate: in flash,
libfwupdate.a, run between flash operations); the buffers (~52 KB) take the place of the
profile's tables. `tools/mkupdate.py` makes the file of frames; `host/fwcheck` runs it
through the receiver on the PC with faults on the bus and in the flash.

**The stages:** the first stage (without a partition table: the image went to a staging
area and the board kept its firmware) was tested on the board on 2026-12-19: 29 frames,
DONE. Now (stage 2) the image goes to the other slot and the board starts it on trial; a
board without the partition table refuses update mode (no slots).

## The C64 side: picoflash.prg

`firmware/tools/picoflash.asm`; the disk: picoflash.prg (`PICOFLASH`) and the update in
parts, `PICOSID.UPD1`, `PICOSID.UPD2`, ... (`tools/mkupdate.py picosid.bin picosid.upd
--parts`: three parts, 474 blocks, for today's lean image). The disk:

    tools/mkupdate.py picosid.bin picosid.upd --parts
    64tass -C -a -o picoflash.prg tools/picoflash.asm
    tools/d64.py -n "PICOSID UPDATE" --id pu picoflash.d64 picoflash.prg=PICOFLASH \
        picosid.upd1=PICOSID.UPD1 picosid.upd2=PICOSID.UPD2 picosid.upd3=PICOSID.UPD3

(`picosid.upd`, the frames in one file, is what `host/fwcheck` checks.) The release
workflow builds this disk (`picoflash.d64`) and the slot layout's UF2s with every release.
`tools/d64.py` is a copy of the author's c64tools `d64.py`.

- Finds the boards: identify at every 32 bytes of $D400-$D7FF (on a C128 not $D600-$D6FF,
  its 80-column chip, there in C64 mode too). A board answers at all its mirrors; a base
  whose answer goes away when a board found already is written to is that board again.
  More than one board: the user picks. Every register access is moved to the chosen base
  (the accesses' operands are listed by a macro and patched). $DE00/$DF00 aren't probed
  (the IDE64 is there).
- LOADs the parts with the KERNAL from the device it was loaded from (so JiffyDOS,
  DolphinDOS, an IDE64 and the like speed it up), each to the RAM after picoflash, up to
  $CFFF (41 KB: under the BASIC ROM too, read with the ROM banked out), and sends that
  part's frames from memory. A part starts with "PU", its number, the parts' count and the
  image's CRC-32: a part of another update stops it. Nothing touches the SID while a part
  loads. On a C128 it runs at 1 MHz.
- A LOAD that fails (carry set) is tried again, 3 times in all, and LOAD's end address
  must match the length in the part's head. A frame the board finds a CRC error in twice
  has its part loaded again, and the frame is taken from that.
- Until 2026-12-19 it read one file a byte at a time (CHRIN). On the U64 2 runs of 4
  stopped with a frame read wrong. The cause was the test, not the loader: the test read
  the C64's screen over the network every 10 s, and each such read halts the C64 for a
  moment, which breaks DolphinDOS's parallel transfer (a LOAD then stops with status $42,
  a timeout; with no reads, LOAD was right every time). Don't read the C64's memory over
  the network while an update loads.
- The LOAD version on the boards (2026-12-19): the U64 with DolphinDOS 2 (its KERNAL, its
  drive ROM, the drive's extra RAM and the parallel cable all on), 3 updates in a row, each
  ~30 s, 0 resends; the C128 (C64 mode, JiffyDOS) 2 in a row, 0 resends.
- The screen: the frame count and the retries, a 40-column bar, and a status line
  (loading a part, sending, the board writing).
- Tested in VICE: the test build (`-D NO_BOARD=1`) takes every frame as answered; VICE's
  SID dump of the run goes through the board's receiver on the PC (`fwcheck --dump`):
  DONE, the exact image, then the reboot frame.
- After DONE: the reboot frame, then up to ~20 s for the board to answer identify again,
  then the confirm ($0F). It says what happened: confirmed (it stays), the new firmware
  didn't start (the old one runs), or no answer (the board goes back by itself).

## The first install (USB, once, before the board goes in for good)

The table is `firmware/picosid/pt.json` (A 0x002000-0x0FEFFF, B 0x0FF000-0x1FBFFF, the rest
unpartitioned). Everything goes through the BOOTSEL drive (the picotool the build makes has
no USB). The table's UF2 is picotool's; `tools/ptuf2.py` makes the blanking UF2s ("absolute"
family: the boot ROM writes them at their flash offsets):

    picotool partition create firmware/picosid/pt.json pt.uf2
    python tools/ptuf2.py <directory>      (blank-a.uf2, blank-b.uf2, blank-table.uf2)

The `pt.uf2` made so (with the table's SHA-256 hash) is the one tested on both boards; it is
kept as `firmware/picosid/pt.uf2`, and the releases ship that file. (picotool as the release
workflow builds it leaves the hash out: the boot ROM would take that table too, but it is
untested.)

Done this way on the board on 2026-12-19 (each drop: BOOTSEL through the 1200-baud reboot,
wait ~5 s for the drive, copy; after the copy the board restarts):

1. Drop `blank-b.uf2`: slot B's first sector erased (the first stage's test image at
   0x0FF000 can't boot later). The old firmware at 0 still boots.
2. Drop `pt.uf2`: the table at 0x000000 (the old firmware's first sector is gone with it,
   and slot A's first 4 KB holds no image). The board comes back as the BOOTSEL drive.
3. Drop `picosid.uf2` (the full build): the boot ROM put it into slot B and started it; its
   first boot erased slot A's first sector. 'i' says "slot B".
4. The settings stayed where they are (0x1FE000, outside the slots).

One file with the table and both slots' sectors (gaps between them) never got written:
Windows reported "semaphore timeout" and the board kept the old firmware. Contiguous files
work. (Windows may still report that error for a file that works, when the board restarts
before the copy is closed: check with 'i'.)

From then on, updates come from the C64. USB still works too: the boot ROM puts a dropped
UF2 into the slot not running and starts it, unmarked (no confirm), and the firmware then
erases the other slot's first sector, so the dropped image is the one that stays.

**Undo** (back to no partition table, or to the original PD-SID firmware; not tried on the
board yet): BOOTSEL (the 1200-baud reboot from our firmware, or the button), drop
`blank-a.uf2` and `blank-b.uf2` (each a restart: then BOOTSEL again), then
`blank-table.uf2`, then the firmware wanted (ours: picosid.uf2; the original: its own .uf2),
which then goes to 0 as before. The settings sector isn't touched. Under the table the
original couldn't run: its reads past its slot would fault.

## Tested on the board (2026-12-19, C128 + U2+, the table installed)

- An update from slot B into A, confirmed: "The new firmware is confirmed: it stays";
  'i': slot A, not on trial.
- The rollback (picoflash `-D AUTO=1 -D NO_CONFIRM=1`): the board came up from slot B "on
  trial", and 30 s later restarted into slot A by itself.
- A USB drop: into the free slot (B), started; the boot ROM erased the other slot's first
  sector itself (boot flags 04). A cold start wasn't tried (USB powers the board); with
  A's first sector erased, only B can start anyway.
- In 3 of 7 runs the transfer failed: twice the C128 crashed (its CPU stopped) during the
  frames that write the most flash (D 6, D 7: 3 and 4 sectors), once picoflash stopped at
  frame 18. Every time the board went back to the firmware it had by itself (60 s without
  a frame, or the `R` frame). The cause, found and fixed the same day, is below.

## The crash during flash writes (found and fixed 2026-12-19)

`tools/bustest.asm` identifies the board, then reads $D41D-$D41F in a loop and logs every
wrong answer at $C000; the console's `F` meanwhile does 60 s of an update's flash work
(erase, program, read back) in a free sector (`G`, `E`, `W`, `R`: none, erase only, program
only, read back only). On the C128 and on a U64 with a second board:

- Without flash work: no wrong answers (millions of reads). With it: 50-220 a minute, and
  the C128 crashed within seconds. The U64 read $FF in exactly one register (no answer at
  all); the C128 read leftovers, and crashed when the answer came a cycle late, on its
  next fetch.
- Erase alone and program alone did it; the read-back alone and core 1's interrupts off
  alone (as long) didn't. Φ2 had no short phases meanwhile (a PIO watch), and giving the
  DMA bus priority didn't help.
- The cause: the flash's commands go through the QMI's direct mode, behind the APB bridge,
  and stall it for microseconds. The audio DMA writes the PWM (APB too), so it waits; the
  DMA has one write port, so the read answer's hops wait behind it.
- The fix (`FlashGuard` in picosid.cpp): the audio DMA is paused around every flash erase
  and program (settings, update, the boot ROM's buy). After it, the same tests on the U64:
  0 wrong answers (full and program only, 60 s each). On the C128: 60 s of `F` under
  bustest, 0 wrong answers and no crash; then 5 updates in a row from the C128 (picoflash
  AUTO, the lean build of 3a9122a), all 30 frames, nothing sent again, each confirmed.

This hit settings saves as well: a save while a program polls the SID could crash it.

## Before the case is closed

The receiver can only be installed over USB, so it must be proven while USB is still
reachable: a whole update driven from the C64 into the other slot; a block with a wrong CRC
(sent again); an unconfirmed image (the board must go back to the old slot by itself: the
firmware's own 2 s watchdog replaces the boot ROM's 16.7 s TBYB one, so the fallback is a
reboot the new firmware does itself 30 s after the boot when no confirm came; a build
without the watchdog, `PICOSID_BOOTSEL_FALLBACK` off, keeps the boot ROM's 16.7 s).

Also to check before the partition table goes on:

- **Restoring the original PD-SID firmware** (for the restore-only backup): with a
  partition table, a dropped UF2 may land in a slot instead of at 0x0. The likely way back:
  BOOTSEL, `picotool erase` (the whole flash), then the original .uf2. Test it.
- **Where a dropped UF2 goes:** the slot not running (datasheet 5.1.18), checked with
  `picotool info -a` on the board.
- **The image source with the IDE64 cartridge on:** the Ultimate's command interface sits
  at $DF1C-$DF1F, the IDE64 in the $DExx/$DFxx area too: check they don't collide.


## Risks to check on the board

- The boot ROM's choice between A and B, and the flash update boot, on this chip (A2 or A4
  stepping: `picotool info`).
- The firmware's 2 s watchdog with a TBYB image (it replaces the boot ROM's 16.7 s one;
  the 30 s deadline is the firmware's own; either way an unconfirmed image isn't booted
  again).
- The raw window (ATRANS1) after a settings save and after the confirm (the boot ROM's
  flash code): the firmware maps it again after the buy; check the settings still read.
- The time from the reboot to the first identify answer (the profile's build): picoflash
  waits up to ~20 s, the trial lasts 30 s.
- Address translation and the read-only data that stays in flash (`.rodata`, 340 KB):
  reads during a flash erase/program would stall: the update path must not touch it.
