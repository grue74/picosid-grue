# profileclass: each chip profile's filter class (light / mid / dark), for picoconf's list and
# docs/config-protocol.md.
#
# The measure: noise on voice 1 through the low-pass (resonance 0, volume 15) at four cutoff
# settings ($D416 = $10, $30, $50, $70), rendered by the full residfp-grue model (refrender);
# the output's spectral centroid at each, as a geometric mean (Hz). A darker filter has a
# lower one.
#
# The classes: the 6581s spread from ~200 Hz to ~2500 Hz (dark < 400 <= mid <= 1000 < light);
# the 8580s are within +-20% of each other (~950-1400 Hz), so they are classed against each
# other (dark < 1100 <= mid <= 1280 < light).
#
# Last, picoconf's list order (its `order` table): per model (the 6581s, then the 8580s),
# the averages first, then the single chips, each part from light to dark (ties by number).
#
# Usage: python profileclass.py <refrender.exe> <work dir>
#   (the profile list is read from docs/config-protocol.md's Profiles table)
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.

import os
import re
import subprocess
import sys
import wave

import numpy as np

PAL = 985248
FCS = (0x10, 0x30, 0x50, 0x70)
SEG = 1.2           # seconds per cutoff setting; the first 0.4 s left out (settling)


def make_dump(path):
    w = [(100, 0x18, 0x1f),     # low-pass, volume 15
         (10, 0x17, 0x01),      # voice 1 filtered, resonance 0
         (10, 0x05, 0x00),
         (10, 0x06, 0xf0),      # sustain 15
         (10, 0x00, 0x00),
         (10, 0x01, 0x40),      # the noise's frequency
         (10, 0x15, 0x00)]
    for fc in FCS:
        w.append((10, 0x16, fc))
        if fc == FCS[0]:
            w.append((10, 0x04, 0x81))      # noise, gate
        w.append((int(SEG * PAL), 0x16, fc))
    with open(path, 'w') as f:
        for dt, r, v in w:
            f.write('%d %d %d\n' % (dt, r, v))


def profiles(doc):
    rows, inside = [], False
    for line in open(doc, encoding='utf-8'):
        line = line.strip()
        if line.startswith('| # | profile |'):
            inside = True
            continue
        if inside and not line:
            break
        m = re.match(r'\|\s*(\d+)\s*\|\s*([^|]+?)\s*\|', line)
        if inside and m:
            rows.append((int(m.group(1)), re.sub(r' \(the (6581 |8580 )?default\)', '', m.group(2))))
    return rows


def brightness(wav):
    w = wave.open(wav)
    sr, ch = w.getframerate(), w.getnchannels()
    x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2')[::ch].astype(float)
    cents = []
    for k in range(len(FCS)):
        a = int((k * SEG + 0.4) * sr)
        seg = x[a:a + sr // 2]
        seg = seg - seg.mean()
        spec = np.abs(np.fft.rfft(seg * np.hanning(len(seg)))) ** 2
        f = np.fft.rfftfreq(len(seg), 1 / sr)
        m = f > 20
        cents.append((spec[m] * f[m]).sum() / spec[m].sum())
    return float(np.exp(np.mean(np.log(cents))))


def classify(hz, is8580):
    lo, hi = (1100, 1280) if is8580 else (400, 1000)
    return 'dark' if hz < lo else 'light' if hz > hi else 'mid'


def main():
    ref, work = sys.argv[1], sys.argv[2]
    here = os.path.dirname(os.path.abspath(__file__))
    doc = os.path.join(here, '..', '..', 'docs', 'config-protocol.md')
    os.makedirs(work, exist_ok=True)
    dump = os.path.join(work, 'noise.dump')
    make_dump(dump)
    found = []
    for num, name in profiles(doc):
        is8580 = name.startswith('8580')
        out = os.path.join(work, 'p%d.wav' % num)
        subprocess.run([ref, dump, out, '8580' if is8580 else '6581', name, '5'], check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        hz = brightness(out)
        print('%2d %-32s %5.0f Hz  %s' % (num, name, hz, classify(hz, is8580)))
        found.append((is8580, 'average' not in name, -hz, num))
    print('picoconf order:', ', '.join(str(f[3]) for f in sorted(found)))


if __name__ == '__main__':
    main()
