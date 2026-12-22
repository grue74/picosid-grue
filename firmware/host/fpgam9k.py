"""M9K blocks for the 6581 filter tables at coarser resolutions (the FPGA study,
docs/next-steps.md D).  python -I fpgam9k.py

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""
import math
# M9K blocks for the 6581 filter's tables (pfilter6581.h), at several table resolutions.
# An M9K holds 512 x 18 (or 1K x 9, 256 x 36); a table of w bits and n entries takes
# ceil(n / depth) blocks per width slice.
def m9k(n, w):
    best = None
    for depth, width in ((8192, 1), (4096, 2), (2048, 4), (1024, 9), (512, 18), (256, 36)):
        b = math.ceil(n / depth) * math.ceil(w / width)
        best = b if best is None else min(best, b)
    return best

def budget(step, avgIndex=False, fcOnCpu=True, vgHead=1024):
    per64k = 65536 // step          # entries per 64K range (the +1 end entry clamped away)
    t = {}
    t['opampRev'] = m9k(per64k, 16)
    t['vcrIds'] = m9k(per64k, 16)
    t['vcrVg'] = m9k(1200 * 64 // step, 18) + m9k(vgHead, 18)
    t['voiceDC+mixDC'] = 2 * m9k(256, 32)
    t['fcDac'] = 0 if fcOnCpu else m9k(2048, 16)
    if avgIndex:                    # summer/mixer indexed by the average: one 64K range each n
        t['summer'] = m9k(5 * per64k, 16)
        t['mixer'] = m9k(8 * per64k, 16)
    else:                           # indexed by the sum: n 64K ranges for n inputs
        t['summer'] = m9k((2 + 3 + 4 + 5 + 6) * per64k, 16)
        t['mixer'] = m9k((1 + 2 + 3 + 4 + 5 + 6 + 7) * per64k + 2, 16)
    t['resonance'] = m9k(16 * per64k, 16)
    t['volume'] = m9k(16 * per64k, 16)
    return t

for name, kw in (('board (64-step, 1K tables)', dict(step=64)),
                 ('128-step', dict(step=128)),
                 ('256-step', dict(step=256)),
                 ('128-step, summer/mixer by average', dict(step=128, avgIndex=True)),
                 ('256-step, summer/mixer by average', dict(step=256, avgIndex=True)),
                 ('512-step, summer/mixer by average', dict(step=512, avgIndex=True))):
    t = budget(**kw)
    print(f"{name:38} total {sum(t.values()):4} M9K   " + ', '.join(f"{k} {v}" for k, v in t.items()))
