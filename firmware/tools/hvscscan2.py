# hvscscan2: every song in HVSC through VICE's vsid and pvcheck, both chip models, for
# core 0's load, exactness against residfp, and what each tune uses (docs/hvsc-scan2.md).
#
# vsid must be a build that logs SID reads (a local branch of a VICE fork, picosid-scan,
# not published): its dump file has SID reads (register 0x100 + chip * 0x20 + reg)
# and the chip number in each write (0x20-0x3f the second SID, ...).
#
# Per song, from the dump (the first SID: the PD-SID's socket):
#   w_00 .. w_18       writes per second to each register (the first second, the init,
#                      left out); peak20: the most writes in a 20 ms window
#   testbit_s          control writes with the test bit set (test-bit samples)
#   other              writes to a second or third SID
#   rd_pot, rd_osc3, rd_env3, rd_wo, rd_other
#                      reads: $D419/$D41A, $D41B, $D41C, the write-only registers, other
#                      chips (rd_capped: VICE stopped logging at 2,000,000)
#   rd_dummy           reads that are the 6502's dummy read of an indexed store (STA
#                      $D400,X reads the address a cycle before writing it; x64 logs it 2
#                      cycles before) or a
#                      read-modify-write: the same register written in the next cycle. These
#                      are not in the other rd_ columns.
#   filt_modes         the filter modes in use (LP/BP/HP combinations with a voice routed
#                      to the filter, seconds each): e.g. "LP:18.2 BP:1.5"
#   bp_s               seconds in a mode with BP (with a voice routed); res_max
#   digi               tags: d418 (>= 2000 $D418 writes/s), pwm (pulse width >= 2000/s),
#                      testbit (>= 2000/s), freq (a frequency register >= 4000/s)
# Per model (81: 6581, 85: 8580), from pvcheck's 20 ms windows and the cost model below:
#   est81, peak81      core 0's estimated cost, CPU cycles per SID cycle (budget 304):
#                      average, worst 20 ms
#   sec81              the worst second; over81: seconds over budget
#   behind81           the most core 0 falls behind, ms (a queue: over-budget windows add,
#                      the rest drain); a stall shows here, not in the average
#   fall81             whole batches run cycle by cycle (sync, ring0), % of SID cycles
#   exact81            "ok" or "DIFFER" (pvcheck against residfp, every cycle)
#
# Usage: python hvscscan2.py <HVSC root> <out.csv> --vsid vsid.exe --pvcheck pvcheck.exe
#            [--seconds 20] [--jobs N] [--work dir] [--until HH:MM] [--old old.csv.gz]
# Resumable: songs already in out.csv are skipped. --until: no new songs after that time
# (the songs running finish). --old: the previous scan, to take the heaviest songs first.
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.

import argparse
import concurrent.futures as cf
import csv
import datetime
import gzip
import os
import re
import subprocess
import sys
import tempfile
import threading

PAL = 985248
WIN = 19705                 # pvcheck's window, SID cycles (20 ms)
BUDGET = 304.0              # CPU cycles per SID cycle at 300 MHz

# The cost model, CPU cycles per SID cycle, calibrated 2026-12-20 on the board's benches
# (normal build, d3c975a): YeyuyS 247.8 (and 270.9 without waveRing0), Sledged 246.9,
# Warped Speeds 271.4, Gloria 225.4 / 241.8.
C_FAST = 241.4              # a cycle of a fast batch, with core 0's fixed share
C_8580 = 16.0               # the 8580's fast path over the 6581's
C_SINGLE = 261.4            # a single cycle (pv_clock), before a write
C_FALL = 667.0              # a batch run as 3 pv_clock calls, over 3 fast cycles
C_WRITE = 18.0
C_OSC = 300.0               # a batch whose oscillator took the exact code
C_ENV = 300.0               # ... whose envelope did
C_SHIFT = 80.0              # ... whose oscillator took waveShift3

REGS = 25
FIELDS = (['path', 'song', 'songs', 'kind', 'model', 'secs', 'writes_s', 'peak20']
          + ['w_%02x' % r for r in range(REGS)]
          + ['testbit_s', 'other', 'rd_pot', 'rd_osc3', 'rd_env3', 'rd_wo', 'rd_other',
             'rd_dummy', 'rd_capped', 'filt_modes', 'bp_s', 'res_max', 'digi']
          + [f + m for m in ('81', '85')
             for f in ('est', 'peak', 'sec', 'over', 'behind', 'fall', 'exact')]
          + ['error'])
MODES = {1: 'LP', 2: 'BP', 3: 'LP+BP', 4: 'HP', 5: 'LP+HP', 6: 'BP+HP', 7: 'LP+BP+HP'}


def header(path):
    b = open(path, 'rb').read(0x7c)
    songs = max(1, int.from_bytes(b[0x0e:0x10], 'big'))
    speed = int.from_bytes(b[0x12:0x16], 'big')
    rsid = b[:4] == b'RSID'
    flags = int.from_bytes(b[0x76:0x78], 'big') if len(b) >= 0x78 else 0
    model = {1: '6581', 2: '8580', 3: 'both'}.get((flags >> 4) & 3, '?')
    basic = b[5] >= 2 and bool(flags & 2)
    return songs, speed, rsid, model, basic


def songs_of(root):
    out = []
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
                out.append((rel, s, songs, kind, model))
    return out


def analyse(dump, filtered, row):
    """the dump: rates, reads, filter use; the first SID's writes to `filtered`"""
    t = pend = 0
    wins = {}
    regs = [0] * REGS
    testbit = other = 0
    rd = dict(pot=0, osc3=0, env3=0, wo=0, other=0, dummy=0)
    nread = 0
    pending = None                  # the last read, until the next access tells its kind

    def count(r):
        reg = r & 0x1f
        if (r >> 5) & 7:
            rd['other'] += 1
        elif reg in (0x19, 0x1a):
            rd['pot'] += 1
        elif reg == 0x1b:
            rd['osc3'] += 1
        elif reg == 0x1c:
            rd['env3'] += 1
        else:
            rd['wo'] += 1
    total = 0
    d417 = d418 = 0
    last = 0                        # the time the filter state last changed
    mode_t = {}
    res_max = 0
    with open(dump) as f, open(filtered, 'w', newline='\n') as out:
        for line in f:
            p = line.split()
            if len(p) != 3:
                continue
            d, r, v = int(p[0]), int(p[1]), int(p[2])
            t += d
            pend += d
            if pending is not None:
                if r < 0x100 and d <= 2 and r == (pending & 0xff):
                    rd['dummy'] += 1
                else:
                    count(pending)
                pending = None
            if r >= 0x100:
                nread += 1
                pending = r
                continue
            if r >= 0x20:
                other += 1
                continue
            out.write('%d %d %d\n' % (pend, r, v))
            pend = 0
            total += 1
            if r in (0x17, 0x18):
                m = (d418 >> 4) & 7 if d417 & 7 else 0
                if m:
                    mode_t[m] = mode_t.get(m, 0) + t - last
                last = t
                if r == 0x17:
                    d417 = v
                else:
                    d418 = v
                if d417 & 7 and (d418 >> 4) & 7:
                    res_max = max(res_max, d417 >> 4)
            if t < PAL or r >= REGS:
                continue
            regs[r] += 1
            k = t // WIN
            wins[k] = wins.get(k, 0) + 1
            if r in (4, 11, 18) and v & 8:
                testbit += 1
    if pending is not None:
        count(pending)
    m = (d418 >> 4) & 7 if d417 & 7 else 0
    if m:
        mode_t[m] = mode_t.get(m, 0) + t - last
    secs = max(1e-9, (t - PAL) / PAL)
    rate = [n / secs for n in regs]
    digi = []
    if rate[0x18] >= 2000:
        digi.append('d418')
    if max(rate[r] for r in (2, 3, 9, 10, 16, 17)) >= 2000:
        digi.append('pwm')
    if testbit / secs >= 2000:
        digi.append('testbit')
    if max(rate[r] for r in (0, 1, 7, 8, 14, 15)) >= 4000:
        digi.append('freq')
    row.update(secs='%.1f' % (t / PAL), writes_s='%.0f' % sum(rate),
               peak20=max(wins.values()) if wins else 0, testbit_s='%.0f' % (testbit / secs),
               other=other, rd_capped=int(nread >= 2000000),
               filt_modes=' '.join('%s:%.1f' % (MODES[m], mode_t[m] / PAL)
                                   for m in sorted(mode_t) if mode_t[m] >= PAL // 10),
               bp_s='%.1f' % (sum(v for m, v in mode_t.items() if m & 2) / PAL),
               res_max=res_max, digi=' '.join(digi))
    for r in range(REGS):
        row['w_%02x' % r] = '%.0f' % rate[r]
    for k, v in rd.items():
        row['rd_' + k] = v
    return total


def cost(w, is8580):
    """a pvcheck window line: singles batches fallbacks writes, then 3 x 4 pv_prof counts"""
    sing, bat, fall, wr = w[:4]
    n = sing + 3 * bat
    if n == 0:
        return 0.0, 0
    p = w[4:]
    c = (C_FAST + (C_8580 if is8580 else 0)) * n + (C_SINGLE - C_FAST) * sing \
        + C_FALL * fall + C_WRITE * wr
    for i in range(3):
        c += C_OSC * p[i * 4] + C_ENV * p[i * 4 + 1] + C_SHIFT * p[i * 4 + 3]
    return c / n, n


def model_run(args, filtered, tmp, is8580, row):
    tag = '85' if is8580 else '81'
    wfile = os.path.join(tmp, 'w%s.txt' % tag)
    cmd = [args.pvcheck] + (['-8'] if is8580 else []) + ['-b', 'dump', filtered]
    env = dict(os.environ, PVCHECK_WINDOWS=wfile)
    try:
        o = subprocess.run(cmd, capture_output=True, text=True, timeout=600, env=env).stdout
    except subprocess.TimeoutExpired:
        row['error'] += 'pvcheck%s timeout ' % tag
        return
    row['exact' + tag] = 'ok' if 'identical' in o else 'DIFFER'
    if not os.path.exists(wfile):
        return
    ws = [list(map(int, l.split())) for l in open(wfile)]
    costs = [cost(w, is8580) for w in ws]
    if not costs:
        return
    tot = sum(c * n for c, n in costs)
    cyc = sum(n for _, n in costs)
    fall = sum(w[2] for w in ws)
    # the worst second: 50 windows
    best = 0.0
    for i in range(max(1, len(costs) - 49)):
        part = costs[i:i + 50]
        cn = sum(n for _, n in part)
        if cn:
            best = max(best, sum(c * n for c, n in part) / cn)
    behind = worst = over = 0.0
    for c, n in costs:
        behind = max(0.0, behind + (c - BUDGET) * n)
        worst = max(worst, behind)
        if c > BUDGET:
            over += n
    row.update({'est' + tag: '%.0f' % (tot / cyc), 'peak' + tag: '%.0f' % max(c for c, _ in costs),
                'sec' + tag: '%.0f' % best, 'over' + tag: '%.2f' % (over / PAL),
                'behind' + tag: '%.1f' % (worst / BUDGET / PAL * 1000),
                'fall' + tag: '%.2f' % (300.0 * fall / cyc)})


def run(job, args):
    rel, song, songs, kind, model = job
    row = dict(path=rel, song=song, songs=songs, kind=kind, model=model, error='')
    with tempfile.TemporaryDirectory(dir=args.work) as tmp:
        dump = os.path.join(tmp, 'd.dump')
        cmd = [args.vsid, '-default', '-sounddev', 'dump', '-soundarg', dump,
               '-soundrate', '11025', '-residsamp', '0',
               '-limitcycles', str(int(args.seconds * PAL)), '-warp', '-tune', str(song),
               os.path.join(args.root, rel)]
        try:
            subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                           timeout=180, env=args.env)
        except subprocess.TimeoutExpired:
            row['error'] = 'vsid timeout '
        if not os.path.exists(dump):
            row['error'] += 'no dump'
            return row
        filtered = os.path.join(tmp, 'f.dump')
        n = analyse(dump, filtered, row)
        os.remove(dump)
        if n > 0:
            model_run(args, filtered, tmp, False, row)
            model_run(args, filtered, tmp, True, row)
    row['error'] = row['error'].strip()
    return row


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('root')
    ap.add_argument('out')
    ap.add_argument('--seconds', type=float, default=20)
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) - 4))
    ap.add_argument('--vsid', required=True)
    ap.add_argument('--pvcheck', required=True)
    ap.add_argument('--work', default=None)
    ap.add_argument('--until', default=None, help='HH:MM: start no songs after this')
    ap.add_argument('--old', default=None, help='the previous scan (csv.gz): heaviest first')
    ap.add_argument('--limit', type=int, default=0, help='only this many songs (a test)')
    ap.add_argument('--only', default=None, help='a file of path,song lines to scan')
    ap.add_argument('--path', default=None, help='prepended to PATH for vsid (its DLLs)')
    args = ap.parse_args()
    args.env = dict(os.environ)
    if args.path:
        args.env['PATH'] = args.path + os.pathsep + args.env.get('PATH', '')

    stop = None
    if args.until:
        hh, mm = map(int, args.until.split(':'))
        now = datetime.datetime.now()
        stop = now.replace(hour=hh, minute=mm, second=0, microsecond=0)
        if stop <= now:
            stop += datetime.timedelta(days=1)

    done = set()
    if os.path.exists(args.out):
        with open(args.out, newline='') as f:
            for r in csv.DictReader(f):
                done.add((r['path'], int(r['song'])))
    jobs = [j for j in songs_of(args.root) if (j[0], j[1]) not in done]
    if args.only:
        want = set()
        for line in open(args.only):
            p, s = line.strip().rsplit(',', 1)
            want.add((p.replace('\\', '/'), int(s)))
        jobs = [j for j in jobs if (j[0], j[1]) in want]
    if args.old:
        heavy = {}
        with gzip.open(args.old, 'rt', newline='') as f:
            for r in csv.DictReader(f):
                heavy[(r['path'], int(r['song']))] = float(r['est_peak'] or 0) * 1e6 \
                    + float(r['writes_s'] or 0)
        jobs.sort(key=lambda j: -heavy.get((j[0], j[1]), 1e12))   # new songs first
    if args.limit:
        jobs = jobs[:args.limit]
    print('%d songs to scan (%d done)' % (len(jobs), len(done)), flush=True)

    new = not os.path.exists(args.out)
    lock = threading.Lock()
    with open(args.out, 'a', newline='') as f, cf.ThreadPoolExecutor(args.jobs) as ex:
        w = csv.DictWriter(f, FIELDS)
        if new:
            w.writeheader()
        it = iter(jobs)
        running = set()
        n = 0

        def submit():
            if stop and datetime.datetime.now() >= stop:
                return False
            j = next(it, None)
            if j is None:
                return False
            running.add(ex.submit(run, j, args))
            return True

        for _ in range(args.jobs * 2):
            if not submit():
                break
        while running:
            fin, _ = cf.wait(running, return_when=cf.FIRST_COMPLETED)
            for fu in fin:
                running.discard(fu)
                try:
                    row = fu.result()
                except Exception as e:      # one song's failure must not stop the scan
                    print('error: %r' % e, flush=True)
                    continue
                with lock:
                    w.writerow(row)
                n += 1
                if n % 200 == 0:
                    f.flush()
                    print('%s %d / %d' % (datetime.datetime.now().strftime('%H:%M'), n,
                                          len(jobs)), flush=True)
                submit()
        f.flush()
    print('done: %d songs' % n, flush=True)


if __name__ == '__main__':
    sys.exit(main())
