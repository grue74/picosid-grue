#!/usr/bin/env python3
"""picosid-grue: the firmware update file for picoflash (docs/firmware-update.md).

    mkupdate.py picosid.bin picosid.upd [--version TEXT] [--block 4096]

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
    return b"".join(out), len(packed), len(blocks)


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
    a = ap.parse_args()
    if not 1 <= a.block <= BLOCK_MAX:
        sys.exit("--block: 1-4096")
    image = open(a.image, "rb").read()
    data, packed, frames = build(image, a.version or git_version(), a.block)
    open(a.out, "wb").write(data)
    print(f"{a.image}: {len(image)} bytes, packed {packed}, {frames} data frames; "
          f"{a.out}: {len(data)} bytes ({-(-len(data) // 254)} disk blocks)")


if __name__ == "__main__":
    main()
