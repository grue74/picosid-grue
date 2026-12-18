# picosid-grue: pfbuild's RESIDFP_SAMPLED profile builds against pfexport's full ones,
# table by table: the largest difference and how many entries differ.
#
#   pfcompare.py <pfbuild outdir> <reference dir: names.txt and <n>/pfparams.c (pfexport)
#                                  or <n>.bin (pfbuild)>
#   pfcompare.py --8580 <pfbuild -8 outdir> <pfref8580 outdir>
#   (a board's dump: host/pfdump.py makes such a dir of it)
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.
import os, re, struct, sys

N = 1025
FIELDS = [('scalars', 'i', 16), ('opampRev', 'H', N), ('vcrIds', 'H', N), ('vcrVg', 'i', 1200),
          ('vcrVgHead', 'i', 1024), ('voiceDC', 'q', 256), ('mixDC', 'q', 256), ('fcDac', 'H', 2048),
          ('summer', 'H', 20 * (N - 1) + 5), ('mixer', 'H', 2 + 28 * (N - 1) + 7),
          ('resonance', 'H', 16 * N), ('volume', 'H', 16 * N)]
# pf8580_params: the scalars (88 bytes), then the tables
FIELDS8580 = [('scalars', 'i', 22), ('opampRev', 'H', N), ('nDac', 'H', 2048),
              ('summer', 'H', 20 * (N - 1) + 5), ('mixer', 'H', 2 + 28 * (N - 1) + 7),
              ('resonance', 'H', 16 * N), ('volume', 'H', 16 * N)]
if '--8580' in sys.argv:
    sys.argv.remove('--8580')
    FIELDS = FIELDS8580


def split(raw):
    t, off = {}, 0
    for name, code, n in FIELDS:
        if code == 'q':
            off = (off + 7) // 8 * 8
        sz = struct.calcsize(code) * n
        t[name] = struct.unpack('<%d%s' % (n, code), raw[off:off + sz])
        off += sz
    return t


def load_c(path):
    s = open(path).read()
    w = s[s.index('pfParamsWords'):]
    w = w[:w.index('};')]
    words = [int(x, 16) for x in re.findall(r'0x[0-9a-f]{8}', w)]
    raw = struct.pack('<%dI' % len(words), *words)
    rest = s[s.index('pfOscDAC'):]
    fl = [float.fromhex(x) for x in re.findall(r'(-?0x[0-9a-fp.+-]+|-?0x0p\+0),', rest)]
    return raw, fl


def main():
    sdir, fdir = sys.argv[1], sys.argv[2]
    snames = open(os.path.join(sdir, 'names.txt')).read().splitlines()
    fnames = open(os.path.join(fdir, 'names.txt')).read().splitlines()
    worst = {}
    for i, name in enumerate(snames):
        if name not in fnames:
            print('no full build of', name)
            continue
        ref_bin = os.path.join(fdir, '%d.bin' % fnames.index(name))
        if os.path.exists(ref_bin):
            rb = open(ref_bin, 'rb').read()
            raw_f = rb[:len(rb) - 4352 * 4]
            fl_f = list(struct.unpack('<4352f', rb[len(rb) - 4352 * 4:]))
        else:
            raw_f, fl_f = load_c(os.path.join(fdir, str(fnames.index(name)), 'pfparams.c'))
        b = open(os.path.join(sdir, '%d.bin' % i), 'rb').read()
        raw_s = b[:len(raw_f)]
        fl_s = struct.unpack('<4352f', b[len(b) - 4352 * 4:])
        a, c = split(raw_f), split(raw_s)
        line = []
        for fname, _, _ in FIELDS:
            d = [abs(x - y) for x, y in zip(a[fname], c[fname])]
            n, m = sum(1 for x in d if x), max(d)
            if n:
                line.append('%s %d (max %d)' % (fname, n, m))
            w = worst.setdefault(fname, [0, 0, ''])
            if m > w[0] or (m == w[0] and n > w[1]):
                worst[fname] = [m, n, name]
        dd = max(abs(x - y) for x, y in zip(fl_f, fl_s)) if len(fl_f) == 4352 else -1
        if dd:
            line.append('voice DACs max %g' % dd)
        print('%-32s %s' % (name, ', '.join(line) if line else 'identical'))
    print('worst per table:')
    for fname, (m, n, name) in worst.items():
        print('  %-10s max %d, %d entries (%s)' % (fname, m, n, name if m else '-'))


main()
