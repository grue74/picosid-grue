# scan2lists: from hvscscan2's CSV, the lists kept in docs/hvsc-scan2/:
#   sid-reads.csv  songs that read the SID (pots, OSC3, ENV3, write-only registers,
#                  another chip's registers); dummy reads of indexed stores left out
#   digi.csv       songs tagged as playing samples ($D418, pulse width, test bit,
#                  frequency), with the write rates the tags come from
#   filter-bp.csv  songs with a voice routed through the band-pass filter
#
# Usage: python scan2lists.py <pass1.csv> <outdir>
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.

import csv
import os
import sys


def num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return 0.0


def write(path, head, rows):
    with open(path, 'w', newline='', encoding='utf-8') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(head)
        w.writerows(rows)
    print('%s: %d songs' % (os.path.basename(path), len(rows)))


def main():
    rows = list(csv.DictReader(open(sys.argv[1], newline='', encoding='utf-8')))
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    key = lambda r: (r['path'], int(r['song']))

    reads = ('rd_pot', 'rd_osc3', 'rd_env3', 'rd_wo', 'rd_other')
    write(os.path.join(out, 'sid-reads.csv'),
          ('path', 'song', 'model', 'secs') + reads,
          [(r['path'], r['song'], r['model'], r['secs']) + tuple(r[k] for k in reads)
           for r in sorted(rows, key=key) if any(num(r[k]) > 0 for k in reads)])

    pw = ('w_02', 'w_03', 'w_09', 'w_0a', 'w_10', 'w_11')
    write(os.path.join(out, 'digi.csv'),
          ('path', 'song', 'model', 'tags', 'd418_s', 'pw_s', 'testbit_s'),
          [(r['path'], r['song'], r['model'], r['digi'], r['w_18'],
            '%.0f' % sum(num(r[k]) for k in pw), r['testbit_s'])
           for r in sorted(rows, key=key) if r['digi']])

    write(os.path.join(out, 'filter-bp.csv'),
          ('path', 'song', 'model', 'bp_s', 'res_max', 'filt_modes'),
          [(r['path'], r['song'], r['model'], r['bp_s'], r['res_max'], r['filt_modes'])
           for r in sorted(rows, key=key) if num(r['bp_s']) > 0])


if __name__ == '__main__':
    main()
