Back to the original PD-SID firmware (removing picosid's firmware slots)

Not tried on a board yet. You need your own copy of the original firmware's .uf2.

Each step is one copy to the BOOTSEL drive (hold the BOOT button while connecting USB, or
open picosid's serial port at 1200 baud). After each copy the board restarts: get the
drive again for the next one.

1. Copy blank-a.uf2     (slot A's start cleared)
2. Copy blank-b.uf2     (slot B's start cleared)
3. Copy blank-table.uf2 (the partition table cleared)
4. Copy the original firmware's .uf2. It goes to the start of the flash, as before.

picosid's settings sector isn't touched. More: docs/updating.md and
docs/firmware-update.md in https://github.com/grue74/picosid-grue
