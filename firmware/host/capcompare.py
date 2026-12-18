"""Compare a buscap capture (the PD-SID in a C64) with VICE's dump of the same tune.

    python capcompare.py <capture.txt> <vice.dump>

The capture starts whenever logging started, so it is aligned to the dump by the first
run of 32 writes (register and value) that occurs in both. Then the two are walked in
step: the writes must agree in register and value; the cycle deltas should too, but a real
C64 and VICE can differ by a few cycles where the player's timing depends on things VICE
models differently (the result shows the spread). After a mismatch, the walk re-aligns.

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""
import collections
import sys

WINDOW = 32


def read_capture(path):
    writes, reads, notes = [], 0, []
    for line in open(path, errors='replace'):
        t = line.split()
        if not t:
            continue
        if t[0] == '#':
            notes.append(line.strip())
        elif t[0] == 'r':
            reads += 1
        elif len(t) >= 3 and t[0].isdigit():
            writes.append((int(t[0]), int(t[1]), int(t[2])))
    return writes, reads, notes


def read_dump(path):
    """VICE's dump: '<delta> <reg> <value>'; a second SID's writes dropped, their cycles kept."""
    writes, pending = [], 0
    for line in open(path):
        t = line.split()
        if len(t) < 3 or not t[0].isdigit():
            continue
        pending += int(t[0])
        reg = int(t[1])
        if reg < 0x20:
            writes.append((pending, reg, int(t[2])))
            pending = 0
    return writes


def find(cap, ci, dump, di_from):
    """The first dump index >= di_from where cap[ci:ci+WINDOW] occurs (register, value)."""
    key = [(r, v) for _, r, v in cap[ci:ci + WINDOW]]
    if len(key) < WINDOW:
        return None
    first = key[0]
    for di in range(di_from, len(dump) - WINDOW + 1):
        if (dump[di][1], dump[di][2]) == first and \
                all((dump[di + k][1], dump[di + k][2]) == key[k] for k in range(WINDOW)):
            return di
    return None


def main():
    cap, reads, notes = read_capture(sys.argv[1])
    dump = read_dump(sys.argv[2])
    print(f'capture: {len(cap)} writes, {reads} reads; dump: {len(dump)} writes')
    lost = [n for n in notes if 'lost' in n and not (' lost 0,' in n and n.endswith('stalls 0'))]
    print(f'status lines with lost accesses or PIO stalls: {len(lost)}')
    for n in lost[:5]:
        print('  ' + n)
    rates = [int(n.split()[1]) for n in notes if 'cycles/s' in n and int(n.split()[1]) > 0]
    if rates:
        print(f'phi2: {min(rates)}-{max(rates)} cycles/s (PAL 985248, NTSC 1022727)')

    ci, di = 1, None        # the first capture delta counts from power-up: skip it
    while ci < len(cap) and di is None:
        di = find(cap, ci, dump, 0)
        if di is None:
            ci += 1
    if di is None:
        print('no run of 32 writes in common: not the same tune, or the bus is read wrong')
        return
    print(f'aligned: capture write {ci} = dump write {di}')

    matched, mismatches, resyncs = 0, 0, 0
    ddiff = collections.Counter()
    shown = 0
    ci += 1
    di += 1
    while ci < len(cap) and di < len(dump):
        (cd, cr, cv), (dd, dr, dv) = cap[ci], dump[di]
        if (cr, cv) == (dr, dv):
            matched += 1
            ddiff[cd - dd] += 1
            ci += 1
            di += 1
            continue
        mismatches += 1
        if shown < 10:
            print(f'  differ: capture {ci} ${cr:02x}={cv:02x} (+{cd}), dump {di} ${dr:02x}={dv:02x} (+{dd})')
            shown += 1
        # re-align: the next window of the capture, in the dump nearby
        nd = find(cap, ci + 1, dump, max(0, di - 1000))
        if nd is None:
            print('  could not re-align; stopped')
            break
        resyncs += 1
        ci += 1
        di = nd

    total = matched + mismatches
    print(f'walked {total} writes: {matched} agree in register and value, {mismatches} differ, '
          f'{resyncs} re-alignments')
    exact = ddiff.get(0, 0)
    print(f'cycle deltas: {exact} of {matched} exact ({100.0 * exact / max(matched, 1):.2f}%)')
    for d, n in sorted(ddiff.items(), key=lambda x: -x[1])[:12]:
        print(f'  {d:+d} cycles: {n}')


if __name__ == '__main__':
    main()
