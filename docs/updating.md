# Updating the firmware

Two ways: from a PC over USB (always works, also for the first install), or from the C64
with `picoflash` (from release 0.3, once the board has its firmware slots). The release
files are on the GitHub release page: `picosid.uf2`, `picoflash.d64`, `pt.uf2` and
`blank-a.uf2`, `blank-b.uf2`, `blank-table.uf2`.

The board's settings (the profile and its options) stay through every update.

## The BOOTSEL drive

Everything over USB goes through the RP2350's boot drive: the board shows up as a USB
drive, and a `.uf2` file copied to it is written to the flash. After the copy the board
restarts (the drive goes away by itself). To get the drive:

- hold the PD-SID's BOOT button while connecting USB, or
- with picosid running and USB connected: open its serial port at 1200 baud and close it
  again (Windows: `mode COM5 baud=1200`, with the board's COM port; Linux:
  `stty -F /dev/ttyACM0 1200`). The board restarts as the drive.

Give the drive a few seconds to appear after each restart.

## From a PC (USB)

Get the BOOTSEL drive, copy `picosid.uf2` to it. That's all.

With the slots installed (below), the dropped firmware goes into the slot not running and
starts; it then stays. Without them, it replaces the firmware at the start of the flash, as
on any RP2350 board.

Keep a copy of the PD-SID's original firmware if you want to go back to it.

## Getting the board ready for updates from the C64 (once, over USB)

The C64 updater writes the new firmware next to the running one (two slots, A and B), so
a failed or broken update never leaves the board without a working firmware. The slots
need a partition table, installed once over USB. Each step is one copy to the BOOTSEL
drive; after each copy the board restarts, so get the drive again for the next one:

1. Copy `blank-b.uf2` (clears slot B's start, so nothing old there can start later).
2. Copy `pt.uf2` (the partition table). The board comes back as the BOOTSEL drive by
   itself: there is no firmware in a slot yet.
3. Copy `picosid.uf2`. The board starts it from a slot.

The board's serial console (`i`) then says which slot runs. If the C64 updater says
"The board has no firmware slots yet", this part hasn't been done.

## From the C64 (picoflash)

Needs: the slots installed (above), and a picosid firmware with the update mode (0.3 or
later) running on the board.

1. Put `picoflash.d64` on a disk, an SD2IEC, an Ultimate's drive or the like. It holds
   `PICOFLASH` and the firmware in parts, `PICOSID.UPD1`, `PICOSID.UPD2`, ...: keep them
   together on the same disk. The firmware on it is the players' build: the same sound,
   without the console's self-test and the PC reference profile (those are in
   `picosid.uf2`, for USB).
2. `LOAD"PICOFLASH",8` (your device number) and `RUN`. On a C128, in C64 mode.
3. picoflash finds the board (if there are several picosids, it asks which one), shows the
   update's version and size, and asks `Update the board's firmware? (Y/N)`.
4. Y: the update runs. The sound is off meanwhile. Keep the power on. The screen shows the
   frames sent and a progress bar. With a stock 1541 it takes a few minutes; with a fast
   loader (JiffyDOS, DolphinDOS, an IDE64, ...) much less: about 30 seconds with
   DolphinDOS on an Ultimate 64.
5. At the end the board checks the whole image, restarts into it, and picoflash confirms
   it: "The new firmware is confirmed: it stays."

If anything goes wrong (a read error, a power cut, the new firmware not starting, no
confirm), the board goes back to the firmware it had; run picoflash again. Running a newer
firmware over USB always works too.

## Back to the original PD-SID firmware

Not tried on a board yet: remove the slots first (BOOTSEL, copy `blank-a.uf2`, BOOTSEL,
copy `blank-b.uf2`, BOOTSEL, copy `blank-table.uf2`), then copy the original firmware's
`.uf2`. The details: [firmware-update.md](firmware-update.md).
