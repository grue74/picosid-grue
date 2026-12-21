# hvscscan: the SID write load of every song in HVSC, to find the tunes that work core 0
# hardest (docs/hvsc-load.md).
#
# Each song plays for a while in VICE's vsid (console mode, warp, the "dump" sound device:
# every SID write with its cycle delta); then from the dump:
#   writes/s        the first SID's writes per second (the first second, the init, left out)
#   peak20          the most writes in a 20 ms window
#   testbit/s       control register writes with the test bit set (sample players)
#   vol/s           $D418 writes (volume / 4-bit samples)
#   other           writes to a second or third SID (multi-SID tunes; the board sees one)
#   est, est_peak   pvcheck's estimate of core 0's cost, CPU cycles per SID cycle: the
#                   average and the worst 20 ms window. Its constants predate the 2026-12-19
#                   speedups and leave out the fixed overhead: a ranking, not the board's
#                   figure (docs/hvsc-load.md has the calibration against the board).
#
# Usage: python hvscscan.py <HVSC root> <out.csv> [--seconds 20] [--jobs N]
#            [--vsid vsid.exe] [--pvcheck pvcheck.exe] [--work dir]
# Resumable: songs already in out.csv are skipped. The CIA-timer and RSID songs go first.
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.

import argparse
import concurrent.futures as cf
import csv
import os
import re
import subprocess
import sys
import tempfile

PAL = 985248
FIELDS = ['path', 'song', 'songs', 'kind', 'model', 'writes_s', 'peak20', 'testbit_s',
          'vol_s', 'other', 'est', 'est_peak', 'error']


def header(path):
    b = open(path, 'rb').read(0x7c)
    songs = max(1, int.from_bytes(b[0x0e:0x10], 'big'))
    speed = int.from_bytes(b[0x12:0x16], 'big')
    rsid = b[:4] == b'RSID'
    flags = int.from_bytes(b[0x76:0x78], 'big') if len(b) >= 0x78 else 0
    model = {1: '6581', 2: '8580', 3: 'both'}.get((flags >> 4) & 3, '?')
    basic = b[5] >= 2 and bool(flags & 2)        # a BASIC program: never a heavy load
    return songs, speed, rsid, model, basic


def songs_of(root):
    first, rest = [], []
    for d, _, fs in os.walk(root):
        for f in sorted(fs):
            if not f.lower().endswith('.sid'):
                continue
            p = os.path.join(d, f)
            rel = os.path.relpath(p, root).replace('\\', '/')
            try:
                songs, speed, rsid, model, basic = header(p)
            except OSError:
                continue
            if basic:
                continue
            for s in range(1, songs + 1):
                cia = bool(speed >> min(s - 1, 31) & 1)
                kind = 'RSID' if rsid else 'CIA' if cia else 'VBI'
                (rest if kind == 'VBI' else first).append((rel, s, songs, kind, model))
    return first + rest


def analyse(dump, filtered):
    t = 0
    start = PAL                              # the first second: the init
    win = PAL // 50
    n = testbit = vol = other = 0
    counts = {}
    end = 0
    with open(dump) as f, open(filtered, 'w', newline='\n') as out:
        pend = 0
        for line in f:
            p = line.split()
            if len(p) != 3:
                continue
            d, r, v = int(p[0]), int(p[1]), int(p[2])
            t += d
            pend += d
            if r >= 0x20:
                other += 1
                continue
            out.write('%d %d %d\n' % (pend, r, v))
            pend = 0
            if t < start:
                continue
            n += 1
            end = t
            k = t // win
            counts[k] = counts.get(k, 0) + 1
            if r in (4, 11, 18) and v & 8:
                testbit += 1
            elif r == 0x18:
                vol += 1
    secs = max(1e-9, (max(end, t) - start) / PAL)
    return (n / secs, max(counts.values()) if counts else 0, testbit / secs, vol / secs,
            other)


def run(job, args):
    rel, song, songs, kind, model = job
    row = dict(path=rel, song=song, songs=songs, kind=kind, model=model, error='')
    with tempfile.TemporaryDirectory(dir=args.work) as tmp:
        dump = os.path.join(tmp, 'd.dump')
        cmd = [args.vsid, '-console', '-sounddev', 'dump', '-soundarg', dump,
               '-limitcycles', str(int(args.seconds * PAL)), '-warp', '-tune', str(song),
               os.path.join(args.root, rel)]
        try:
            subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           timeout=120)
        except subprocess.TimeoutExpired:
            row['error'] = 'vsid timeout'
        if not os.path.exists(dump):
            row['error'] = row['error'] or 'no dump'
            return row
        filtered = os.path.join(tmp, 'f.dump')
        ws, peak, tb, vol, other = analyse(dump, filtered)
        row.update(writes_s='%.0f' % ws, peak20=peak, testbit_s='%.0f' % tb, vol_s='%.0f' % vol,
                   other=other)
        if ws > 0:
            pv = [args.pvcheck] + (['-8'] if model == '8580' else []) + ['-b', 'dump', filtered]
            try:
                o = subprocess.run(pv, capture_output=True, text=True, timeout=300).stdout
                m = re.search(r'average (\d+); worst 20 ms windows:\n\s+[\d.]+ s: (\d+)', o)
                if m:
                    row['est'], row['est_peak'] = m.group(1), m.group(2)
                if 'identical' not in o:
                    row['error'] = 'pvcheck differs'
            except subprocess.TimeoutExpired:
                row['error'] = 'pvcheck timeout'
    return row


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument('root')
    ap.add_argument('out')
    ap.add_argument('--seconds', type=float, default=20)
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) - 4))
    ap.add_argument('--vsid', default='vsid')
    ap.add_argument('--pvcheck', default=os.path.join(here, '..', 'host', 'build', 'pvcheck.exe'))
    ap.add_argument('--work', default=None)
    args = ap.parse_args()

    done = set()
    if os.path.exists(args.out):
        with open(args.out, newline='') as f:
            for r in csv.DictReader(f):
                done.add((r['path'], int(r['song'])))
    jobs = [j for j in songs_of(args.root) if (j[0], j[1]) not in done]
    print('%d songs to scan (%d done)' % (len(jobs), len(done)), flush=True)
    new = not os.path.exists(args.out)
    with open(args.out, 'a', newline='') as f, cf.ThreadPoolExecutor(args.jobs) as ex:
        w = csv.DictWriter(f, FIELDS)
        if new:
            w.writeheader()
        futs = [ex.submit(run, j, args) for j in jobs]
        for i, fu in enumerate(cf.as_completed(futs), 1):
            w.writerow(fu.result())
            if i % 200 == 0:
                f.flush()
                print('%d / %d' % (i, len(jobs)), flush=True)


if __name__ == '__main__':
    sys.exit(main())
