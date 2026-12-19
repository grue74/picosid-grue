#!/usr/bin/env python3
"""picosid-grue: the firmware update file for picoflash (docs/firmware-update.md).

    mkupdate.py picosid.bin picosid.upd [--version TEXT] [--block 4096] [--parts]

The image (a PICOSID_LEAN build's picosid.bin) is packed as one raw deflate stream (zlib,
level 9, 32 KB window) and cut into frames exactly as the C64 sends them, one after the
other:

    kind (1)  'H', 'D' or 'E'      -> $D41E
    number (2, low first)          -> $D41D ...
    length (2, low first): the data's bytes, 0-4096
    data
    CRC-16/CCITT-FALSE (2, low first) of kind, number, length and data

'H' 0: the header (magic "PSFW", format 1, the data frames' count, the image's length and
CRC-32, a version text),
'D' 0..n-1: the packed stream, 'E' n: the end. picoflash reads a frame's first five bytes,
then length + 2 more, and sends them.

--parts also writes the frames as PRG files for picoflash's LOAD, picosid.upd1,
picosid.upd2, ... (on the disk PICOSID.UPD1, ...): each up to PART_MAX bytes, whole frames
only, after a head of 10 bytes: "PU", the part's number (1-), the parts' count, the image's
CRC-32 (the header frame's), the frames' length (2 bytes: picoflash checks LOAD's end
address against it). The load address is PART_BUF (picoflash loads them there
anyway, with secondary address 0).

The image in the file is marked "try before you buy" (the TBYB flag in its IMAGE_DEF's
IMAGE_TYPE item): the boot ROM starts it once after the update, and it stays only when the
C64 confirms it (picoflash, command $0F). The .uf2 for USB stays unmarked.
"""

import argparse
import binascii
import struct
import subprocess
import sys
import zlib

MAGIC = 0x57465350      # "PSFW"
FORMAT = 1
BLOCK_MAX = 4096
PART_MAX = 41 * 1024                # picoflash.asm's PART_MAX: a part, its head included
PART_BUF = 0x2900                   # picoflash.asm's PART_BUF (the load address)
PART_HEAD = 10
BLOCK_MARKER_START = 0xFFFFDED3     # the SDK's boot/picobin.h
ITEM_IMAGE_TYPE = 0x42              # PICOBIN_BLOCK_ITEM_1BS_IMAGE_TYPE, 1 word
IMAGE_TYPE_EXE = 0x0001             # PICOBIN_IMAGE_TYPE_IMAGE_TYPE: EXE (bits 0-3)
IMAGE_TYPE_TBYB = 0x8000            # PICOBIN_IMAGE_TYPE_EXE_TBYB_BITS


def mark_tbyb(image):
    """The image with the TBYB flag set: the boot ROM looks for the IMAGE_DEF in the first
    4 KB; the SDK's starts with the IMAGE_TYPE item (crt0's embedded block)."""
    marker = struct.pack("<I", BLOCK_MARKER_START)
    at = [i for i in range(0, 4096, 4) if image[i:i + 4] == marker]
    if len(at) != 1:
        sys.exit(f"the image's first 4 KB has {len(at)} block markers, not 1")
    i = at[0] + 4
    if image[i] != ITEM_IMAGE_TYPE or image[i + 1] != 1:
        sys.exit("the block doesn't start with an IMAGE_TYPE item")
    flags = struct.unpack_from("<H", image, i + 2)[0]
    if flags & 0x000F != IMAGE_TYPE_EXE:
        sys.exit(f"not an executable image (IMAGE_TYPE {flags:04x})")
    out = bytearray(image)
    struct.pack_into("<H", out, i + 2, flags | IMAGE_TYPE_TBYB)
    return bytes(out)


def frame(kind, number, data):
    head = bytes([ord(kind)]) + struct.pack("<HH", number, len(data))
    crc = binascii.crc_hqx(head + data, 0xFFFF)
    return head + data + struct.pack("<H", crc)


def build(image, version, block=BLOCK_MAX):
    co = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    packed = co.compress(image) + co.flush()
    v = version.encode("ascii", "replace")[:15]
    blocks = [packed[i:i + block] for i in range(0, len(packed), block)]
    if len(blocks) > 65535:
        sys.exit("too many frames: a bigger --block")
    header = struct.pack("<IBxHII16s", MAGIC, FORMAT, len(blocks), len(image), zlib.crc32(image), v)
    out = [frame("H", 0, header)]
    for i, b in enumerate(blocks):
        out.append(frame("D", i, b))
    out.append(frame("E", len(blocks), b""))
    return out, len(packed), len(blocks), zlib.crc32(image)


def parts(frames, image_crc):
    """The frames in parts for picoflash's LOAD: whole frames, PART_MAX bytes at most a
    part (its head included), as PRG files (the load address first)."""
    groups, cur, size = [], [], PART_HEAD
    for f in frames:
        if size + len(f) > PART_MAX and cur:
            groups.append(cur)
            cur, size = [], PART_HEAD
        cur.append(f)
        size += len(f)
    groups.append(cur)
    if len(groups) > 9:
        sys.exit("more than 9 parts: picoflash names them PICOSID.UPD1-9")
    out = []
    for n, g in enumerate(groups, 1):
        body = b"".join(g)
        head = b"PU" + bytes([n, len(groups)]) + struct.pack("<IH", image_crc, len(body))
        out.append(struct.pack("<H", PART_BUF) + head + body)
    return out


def git_version():
    try:
        return subprocess.run(["git", "describe", "--always", "--dirty"], capture_output=True,
                              text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("image")
    ap.add_argument("out")
    ap.add_argument("--version", help="the version text (default: git describe)")
    ap.add_argument("--block", type=int, default=BLOCK_MAX, help="packed bytes per frame")
    ap.add_argument("--parts", action="store_true",
                    help="also write the parts for picoflash: OUT1, OUT2, ...")
    a = ap.parse_args()
    if not 1 <= a.block <= BLOCK_MAX:
        sys.exit("--block: 1-4096")
    image = mark_tbyb(open(a.image, "rb").read())
    out, packed, frames, image_crc = build(image, a.version or git_version(), a.block)
    data = b"".join(out)
    open(a.out, "wb").write(data)
    print(f"{a.image}: {len(image)} bytes, packed {packed}, {frames} data frames; "
          f"{a.out}: {len(data)} bytes ({-(-len(data) // 254)} disk blocks)")
    if a.parts:
        for n, p in enumerate(parts(out, image_crc), 1):
            name = f"{a.out}{n}"
            open(name, "wb").write(p)
            print(f"{name}: {len(p) - 2} bytes ({-(-len(p) // 254)} disk blocks)")


if __name__ == "__main__":
    main()
