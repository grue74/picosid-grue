"""dump2prg: a SID register dump into a C64 program that plays it (dumpplay.asm).

  python dump2prg.py <dump> <out.prg> [--from S] [--seconds N] [--voices 123]

The dump: "delta register value" lines (delta in SID cycles, PAL). --from starts S seconds in,
with the registers' values at that point written first. --voices keeps the writes of those
voices only (the filter and volume registers always). The table holds about 17000 writes; a
longer dump is cut, with a note. The timing is as exact as a raster line (63 cycles).
"""
import argparse, os, subprocess, sys

CYCLES_PER_SECOND = 985248
CYCLES_PER_LINE = 63
TABLE_BYTES = 0xd000 - 0x0900


def main():
    a = argparse.ArgumentParser()
    a.add_argument("dump"); a.add_argument("prg")
    a.add_argument("--from", dest="start", type=float, default=0.0)
    a.add_argument("--seconds", type=float, default=0.0)
    a.add_argument("--voices", default="123")
    o = a.parse_args()

    keep = set(range(21, 25))
    for v in o.voices:
        keep |= set(range((int(v) - 1) * 7, int(v) * 7))
    start = int(o.start * CYCLES_PER_SECOND)
    end = start + int(o.seconds * CYCLES_PER_SECOND) if o.seconds else None

    writes, state, t = [], {}, 0
    for line in open(o.dump):
        f = line.split()
        if len(f) != 3 or not f[0].isdigit():
            continue
        t += int(f[0]); reg, val = int(f[1]), int(f[2])
        if reg > 24:
            continue
        if t < start:
            state[reg] = val
            continue
        if end is not None and t >= end:
            break
        if reg in keep:
            writes.append((t - start, reg, val))
    # the state at the start (the control registers last: their gates after the ADSR)
    first = [(0, r, state[r]) for r in sorted(state, key=lambda r: (r % 7 == 4, r)) if r in keep]
    writes = first + writes

    table, line, cut = bytearray(), 0, None
    for t, reg, val in writes:
        target = t // CYCLES_PER_LINE
        wait = target - line
        while wait > 255:
            table += bytes((255, 0xfe, 0)); wait -= 255
        entry = bytes((wait, reg, val))
        if len(table) + len(entry) + 3 > TABLE_BYTES:
            cut = t
            break
        table += entry
        line = target
    table += bytes((0, 0xff, 0))

    here = os.path.dirname(os.path.abspath(__file__))
    out = os.path.abspath(o.prg)
    open(os.path.join(os.path.dirname(out), "dumpplay.bin"), "wb").write(table)
    subprocess.run(["64tass", "-a", "-q", "-I", os.path.dirname(out), "-o", out,
                    os.path.join(here, "dumpplay.asm")], check=True)
    played = (cut if cut is not None else (writes[-1][0] if writes else 0)) / CYCLES_PER_SECOND
    print(f"{len(writes)} writes, {len(table)} table bytes, {played:.1f} s"
          + (f" (cut: the table is full at {played:.1f} s)" if cut is not None else ""))


if __name__ == "__main__":
    sys.exit(main())
