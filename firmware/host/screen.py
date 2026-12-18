"""Screens the ablation renders against their reference (a quick filter before ABX).

    python -I screen.py [out/ablation] [reference variant] [variant,variant,...]

For every profile/variant/tune: the level difference (dB), the null residual after level
matching (dB below the reference: higher = closer; phase-sensitive, so strict), and the
log-spectral distance (dB, mean over time-frequency cells within 60 dB of the frame's
peak, 30 Hz-16 kHz: lower = closer; insensitive to phase, nearer to what is heard).

Copyright 2026 Jarkko Lehti. GPL v2 or later.
"""

import os
import sys
import wave

import numpy as np


def load(path):
    with wave.open(path) as w:
        x = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').astype(np.float64) / 32768
        return x, w.getframerate()


def lsd(x, r, sr, n=2048):
    hop = n // 2
    win = np.hanning(n)
    frames = (min(len(x), len(r)) - n) // hop
    lo, hi = int(30 * n / sr), int(16000 * n / sr)
    total, count = 0.0, 0
    for f in range(frames):
        a = np.abs(np.fft.rfft(x[f * hop:f * hop + n] * win))[lo:hi]
        b = np.abs(np.fft.rfft(r[f * hop:f * hop + n] * win))[lo:hi]
        db_a = 20 * np.log10(a + 1e-9)
        db_b = 20 * np.log10(b + 1e-9)
        keep = db_b > db_b.max() - 60
        if db_b.max() < -90 or not keep.any():
            continue
        total += np.abs(db_a[keep] - db_b[keep]).sum()
        count += keep.sum()
    return total / count if count else float('nan')


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), 'out', 'ablation')
    refname = sys.argv[2] if len(sys.argv) > 2 else 'ref'
    only = sys.argv[3].split(',') if len(sys.argv) > 3 else None
    for prof in sorted(os.listdir(root)):
        pdir = os.path.join(root, prof)
        if not os.path.isdir(os.path.join(pdir, refname)):
            continue
        tunes = sorted(f for f in os.listdir(os.path.join(pdir, refname)) if f.endswith('.wav'))
        variants = sorted(v for v in os.listdir(pdir) if v != refname and (only is None or v in only))
        print(f'\n== {prof} vs {refname}: level dB / null dB (higher = closer) / LSD dB (lower = closer)')
        print(f'{"variant":12s}' + ''.join(f'{t[:-4][:14]:>22s}' for t in tunes))
        for var in variants:
            row = f'{var:12s}'
            for t in tunes:
                r, sr = load(os.path.join(pdir, refname, t))
                x, _ = load(os.path.join(pdir, var, t))
                m = min(len(x), len(r))
                x, r = x[:m], r[:m]
                g = np.dot(x, r) / max(np.dot(x, x), 1e-12)
                level = 20 * np.log10(max(abs(g), 1e-12))
                res = r - g * x
                null = 10 * np.log10(np.dot(r, r) / max(np.dot(res, res), 1e-15))
                row += f'{-level:+6.1f}/{null:5.1f}/{lsd(g * x, r, sr):4.1f}  '
            print(row)


if __name__ == '__main__':
    main()
