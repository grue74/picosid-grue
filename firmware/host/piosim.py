"""Runs the firmware's bus PIO program (core/buspio.h, as piodump prints it) on a simulated
C64 bus, PIO cycle by PIO cycle, and checks the words it pushes.

    python -I piosim.py <piodump.exe> <dump> <packed_words.bin> [SID cycles]

- The bus: Φ2 at 985248 Hz (304.49 PIO cycles at 300 MHz), low then high; /CS, R/W and the
  address valid only from 30 PIO cycles after the rise until the fall, the data from 110 (a
  C128 at 2 MHz: at 100 the byte before was still there; junk before that); GPIO inputs
  seen 2 PIO cycles late (the synchronizers).
- Two bus patterns: the dump (as sidpipe.h's packDump: one idle cycle first) and a random
  one (reads, back-to-back accesses, idle runs of 30-34, 63-65 and long ones, /RES low).
- Expected words from the plain rule (an access: its pins and 31 - the idle cycles before
  it; every 32nd idle cycle in a row: its pins and 63). For the dump also the C packDump words
  (bit 15, Φ2, masked: the CPU ignores it).

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""
import random
import subprocess
import sys

P = 300e6 / 985248
HALF = P / 2
SYNC = 2
PHI2, CS, RW, RES = 15, 13, 16, 17


def program(exe):
    return [int(x, 16) for x in subprocess.run([exe], capture_output=True, text=True).stdout.split()]


class Bus:
    """cycles: list of (access, rw, addr, data, res) per Φ2 cycle"""

    def __init__(self, cycles, seed=1):
        self.c = cycles
        self.rnd = random.Random(seed)

    def pins(self, t):
        t -= SYNC
        k = int(t // P)
        ph = t - k * P
        # Φ2 runs before and after the pattern too: idle cycles there
        access, rw, addr, data, res = self.c[k] if 0 <= k < len(self.c) else (False, True, 0, 0, True)
        v = (1 << RES) if res else 0
        if ph < HALF:
            return v | (1 << CS) | (1 << RW) | self.rnd.getrandbits(8)
        v |= 1 << PHI2
        if ph >= HALF + 30 and access:
            v |= addr << 21
        else:
            v |= 1 << CS
        if ph >= HALF + 30 and not (access and not rw):
            v |= 1 << RW
        v |= data if ph >= HALF + 110 else self.rnd.getrandbits(8)
        return v

    def next_edge(self, t, pin, level):
        """the first PIO cycle >= t where Φ2 reads level (computed from the edges)"""
        assert pin == PHI2
        if ((self.pins(t) >> pin) & 1) == level:
            return t
        u = t - SYNC
        k = u // P
        edge = SYNC + k * P + (HALF if level else P)   # the edge's exact time
        e = int(edge)
        e = e if e >= edge else e + 1
        assert e > t
        return e


def run(prog, bus, ncycles):
    words = []
    pc, x, isr, cnt, t = 0, 0, 0, 0, 0
    end = ncycles * P + HALF + 200
    while t < end:
        ins = prog[pc]
        op = ins >> 13
        delay = (ins >> 8) & 31
        a5 = ins & 31
        nxt = pc + 1
        if op == 0:                                     # JMP
            cond = (ins >> 5) & 7
            if cond == 0:
                go = True
            elif cond == 2:                             # X--
                go = x != 0
                x = (x - 1) & 0xffffffff
            elif cond == 6:                             # PIN (the JMP pin: /CS)
                go = (bus.pins(t) >> CS) & 1 == 1
            else:
                raise ValueError(hex(ins))
            if go:
                nxt = a5
        elif op == 1:                                   # WAIT gpio
            assert (ins >> 5) & 3 == 0
            t = bus.next_edge(t, a5, (ins >> 7) & 1)
        elif op == 2:                                   # IN, shift right, autopush 32
            src = (ins >> 5) & 7
            n = a5 or 32
            val = bus.pins(t) if src == 0 else x if src == 1 else None
            assert val is not None
            isr = ((isr >> n) | ((val & ((1 << n) - 1)) << (32 - n))) & 0xffffffff
            cnt += n
            if cnt >= 32:
                words.append(isr)
                isr, cnt = 0, 0
        elif op == 5:                                   # MOV (the nops: mov y, y)
            pass
        elif op == 7:                                   # SET
            assert (ins >> 5) & 7 == 1
            x = a5
        else:
            raise ValueError(hex(ins))
        t += 1 + delay
        pc = nxt % len(prog)
    return words


def expected(cycles):
    out, run_ = [], 0
    for access, rw, addr, data, res in cycles:
        v = (1 << PHI2) | data | ((1 << RES) if res else 0)
        if access:
            v |= addr << 21
            if rw:
                v |= 1 << RW
            out.append(v | ((31 - run_) << 26))
            run_ = 0
        else:
            v |= (1 << CS) | (1 << RW)
            run_ += 1
            if run_ == 32:
                out.append(v | (63 << 26))
                run_ = 0
    return out


def dump_cycles(path, limit):
    c = [(False, True, 0, 0, True)]                 # packDump's first idle cycle
    for line in open(path):
        p = line.split()
        if len(p) != 3:
            continue
        d, reg, val = int(p[0]), int(p[1]), int(p[2])
        c += [(False, True, 0, 0, True)] * (d - 1)
        c.append((True, False, reg, val, True))
        if len(c) >= limit:
            break
    return c[:limit]


def random_cycles(n, seed=7):
    r = random.Random(seed)
    c = []
    while len(c) < n:
        k = r.random()
        if k < 0.3:
            gap = r.choice([0, 0, 1, 2, 3, 30, 31, 32, 33, 34, 62, 63, 64, 65, 96, 500])
        else:
            gap = r.randrange(0, 40)
        res = r.random() > 0.02
        c += [(False, True, 0, r.getrandbits(8), res)] * gap
        c.append((True, r.random() < 0.3, r.randrange(32), r.getrandbits(8), res))
    return c[:n]


def compare(name, got, want, mask=0xffffffff):
    m = min(len(got), len(want))
    bad = [i for i in range(m) if (got[i] & mask) != (want[i] & mask)]
    # the last few words may still be in flight at the end of the run
    ok = not bad and len(got) <= len(want) and len(want) - len(got) <= 1
    print(f"{name}: {len(got)} words, expected {len(want)}: "
          + ("OK" if ok else f"{len(bad)} differ, first at {bad[:1]}"))
    if bad:
        i = bad[0]
        print(f"  got {got[i]:08x} want {want[i]:08x}")
    return ok


def main():
    exe, dump, packed = sys.argv[1:4]
    n = int(sys.argv[4]) if len(sys.argv) > 4 else 300000
    prog = program(exe)
    ok = True
    c = dump_cycles(dump, n)
    got = run(prog, Bus(c), len(c))
    want = expected(c)
    ok &= compare("dump vs the rule", got, want)
    import struct
    raw = open(packed, 'rb').read()
    cw = list(struct.unpack(f'<{len(raw) // 4}I', raw))[:len(want)]
    ok &= compare("dump vs C packDump (bit 15 masked)", got, cw, ~(1 << PHI2) & 0xffffffff)
    c = random_cycles(n // 2)
    ok &= compare("random bus vs the rule", run(prog, Bus(c, 3), len(c)), expected(c))
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
