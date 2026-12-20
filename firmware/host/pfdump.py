# picosid-grue: the board's profile dump (the 'd' key) into a pfbuild-style dir, for
# pfcompare.py against the PC's build of the same profile:
#
#   board.ps1 send d 30 > dump.txt     (a few times: dump1.txt, dump2.txt, ...)
#   pfdump.py dump1.txt dump2.txt out/boarddump
#   pfbuild out/pcbuild 3
#   pfcompare.py out/boarddump out/pcbuild
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.
import os, re, sys

# Several dumps of the same profile may be given: the USB console loses bytes now and then
# (a line comes shortened or glued to the next), so each offset takes a line that fits:
# 64 bytes, or a section's shorter last line that the next offset continues.
#
#   pfdump.py dump1.txt [dump2.txt ...] out/boarddump

files, outdir = sys.argv[1:-1], sys.argv[-1]
name, cands = None, {}
for path in files:
    text = open(path, encoding='utf-8', errors='replace').read()
    m = re.search(r'# dump: profile (-?\d+) "([^"]*)"', text)
    if not m or '# dump end' not in text:
        print('%s: no whole dump, left out' % path)
        continue
    if name is None:
        name = m.groups()
    elif name != m.groups():
        sys.exit('%s: another profile (%s)' % (path, m.group(2)))
    for off, hexs in re.findall(r'^D ([0-9a-f]{6}) ([0-9a-f]+)\s*$', text, re.M):
        if len(hexs) % 2 == 0 and len(hexs) <= 128:
            cands.setdefault(int(off, 16), set()).add(bytes.fromhex(hexs))
if name is None:
    sys.exit('no whole dump')
end = max(o + max(len(b) for b in bs) for o, bs in cands.items())
blob = bytearray()
while len(blob) < end:
    pos = len(blob)
    fits = [b for b in cands.get(pos, ()) if len(b) == 64 or pos + len(b) in cands or pos + len(b) == end]
    if not fits:
        sys.exit('no good line at %06x (dump again and give all the dumps)' % pos)
    if len({b for b in fits if len(b) == len(max(fits, key=len))}) > 1:
        sys.exit('dumps disagree at %06x' % pos)
    blob += max(fits, key=len)
os.makedirs(outdir, exist_ok=True)
open(os.path.join(outdir, '0.bin'), 'wb').write(blob)
open(os.path.join(outdir, 'names.txt'), 'w').write(name[1] + '\n')
print('profile %s "%s": %d bytes' % (name[0], name[1], len(blob)))
