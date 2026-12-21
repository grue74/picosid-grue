# scan2pick: from hvscscan2's first pass, the songs worth a longer second pass: the N
# heaviest by either model's worst second, and every song that went over budget, fell
# behind, ran whole batches cycle by cycle (fall > 1%) or differed from residfp.
#
# Usage: python scan2pick.py <pass1.csv> <out.txt> [N]
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.

import csv
import sys


def num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return 0.0


def main():
    rows = list(csv.DictReader(open(sys.argv[1], newline='')))
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 300
    pick = {}
    for r in sorted(rows, key=lambda r: -max(num(r['sec81']), num(r['sec85'])))[:n]:
        pick[(r['path'], r['song'])] = 1
    for r in rows:
        if any(num(r['over' + m]) > 0 or num(r['behind' + m]) > 0 or num(r['fall' + m]) > 1
               or r['exact' + m] == 'DIFFER' for m in ('81', '85')):
            pick[(r['path'], r['song'])] = 1
    with open(sys.argv[2], 'w') as f:
        for p, s in pick:
            f.write('%s,%s\n' % (p, s))
    print('%d songs' % len(pick))


if __name__ == '__main__':
    main()
