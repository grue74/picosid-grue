# a filter stress dump: all voices routed, resonance 15, cutoff swept to 2047 and held,
# for LP, BP and HP; gate pulses at the top cutoff
import sys
CLK = 985248
out = []
def w(delta, reg, val):
    out.append(f"{delta} {reg} {val}")
def freq(v, hz):
    f = int(hz * (1 << 24) / CLK)
    w(20, v * 7, f & 255); w(20, v * 7 + 1, f >> 8)
def fc(x):
    w(10, 0x15, x & 7); w(10, 0x16, x >> 3)
w(1000, 0x18, 0x0f)
freq(0, 110); w(20, 2, 0); w(20, 3, 8)           # voice 1: saw 110 Hz
freq(1, 880); w(20, 9, 0); w(20, 10, 8)          # voice 2: pulse 880 Hz, 50%
freq(2, 3000)                                    # voice 3: noise
for v in range(3):
    w(20, v * 7 + 5, 0x00); w(20, v * 7 + 6, 0xf0)
w(20, 4, 0x21); w(20, 11, 0x41); w(20, 18, 0x81)
for mode in (0x10, 0x20, 0x40):
    w(20, 0x17, 0xf7)                            # resonance 15, voices 1-3 filtered
    w(20, 0x18, mode | 0x0f)
    for x in range(0, 2048, 8):                  # ~2 s up
        fc(x); w(7700, 0x1f, 0)                  # (a write to $1f: nothing, a delay)
    for k in range(20):                          # gate pulses at the top
        w(12000, 4, 0x20); w(12000, 4, 0x21)
    for x in range(2047, -1, -16):               # ~1 s down
        fc(x); w(7700, 0x1f, 0)
open(sys.argv[1], 'w').write("\n".join(out) + "\n")
