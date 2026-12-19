#!/usr/bin/env python3
"""picosid-grue: UF2 files for the partition table's install and removal through the BOOTSEL
drive (docs/firmware-update.md, "The first install"). No picotool on USB needed.

    ptuf2.py out-directory

Writes (all with the "absolute" UF2 family: the boot ROM writes them at these flash offsets
whatever is there; absolute downloads are allowed by default, and by our table's
unpartitioned space):

  blank-a.uf2     0xFF over slot A's first sector (0x002000)
  blank-b.uf2     0xFF over slot B's first sector (0x0FF000)
  blank-table.uf2 0xFF over 0x000000-0x001FFF: the table gone (the undo)

The table itself is picotool's: `picotool partition create firmware/picosid/pt.json pt.uf2`
(one block at 0x000000), dropped on its own.

Each file is one contiguous run of blocks: on the board (2026-12-19) a single file with the
table and both slots' sectors (gaps between them) never got written, while a contiguous
16-block file and picotool's one-block table did. The boot ROM looks for an image only in a
slot's first 4 KB, so a blanked first sector makes an old image there unbootable. The
settings (0x1FE000) are never touched.
"""

import os
import struct
import sys

UF2_MAGIC0 = 0x0A324655
UF2_MAGIC1 = 0x9E5D5157
UF2_MAGIC_END = 0x0AB16F30
UF2_FLAG_FAMILY = 0x00002000
FAMILY_ABSOLUTE = 0xE48BFF57
XIP_BASE = 0x10000000
PAGE = 256
SECTOR = 4096
SLOT_A = 0x002000           # firmware/picosid/pt.json
SLOT_B = 0x0FF000


def blank_uf2(path, start, length):
    """0xFF over [start, start + length): one contiguous run of 256-byte blocks"""
    n = length // PAGE
    out = bytearray()
    for k in range(n):
        out += struct.pack("<8I", UF2_MAGIC0, UF2_MAGIC1, UF2_FLAG_FAMILY,
                           XIP_BASE + start + k * PAGE, PAGE, k, n, FAMILY_ABSOLUTE)
        out += b"\xff" * PAGE + bytes(476 - PAGE) + struct.pack("<I", UF2_MAGIC_END)
    open(path, "wb").write(out)
    print(f"{path}: 0xFF over {start:06x}-{start + length - 1:06x} ({n} blocks)")


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.split("\n\n")[1])
    d = sys.argv[1]
    blank_uf2(os.path.join(d, "blank-a.uf2"), SLOT_A, SECTOR)
    blank_uf2(os.path.join(d, "blank-b.uf2"), SLOT_B, SECTOR)
    blank_uf2(os.path.join(d, "blank-table.uf2"), 0, SLOT_A)


if __name__ == "__main__":
    main()
