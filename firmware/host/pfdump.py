# picosid-grue: the board's profile dump (the 'd' key) into a pfbuild-style dir, for
# pfcompare.py against the PC's build of the same profile:
#
#   board.ps1 send d 30 > dump.txt
#   pfdump.py dump.txt out/boarddump
#   pfbuild out/pcbuild 3
#   pfcompare.py out/boarddump out/pcbuild
#
# Copyright 2026 Jarkko Lehti. GPL v2 or later.
import os, re, sys

text = open(sys.argv[1], encoding='utf-8', errors='replace').read()
m = re.search(r'# dump: profile (-?\d+) "([^"]*)"', text)
if not m:
    sys.exit('no "# dump:" line')
data = {}
for off, hexs in re.findall(r'^D ([0-9a-f]{6}) ([0-9a-f]+)\s*$', text, re.M):
    data[int(off, 16)] = bytes.fromhex(hexs)
blob = bytearray()
for off in sorted(data):
    if off != len(blob):
        sys.exit('a gap at %06x (a line lost?)' % len(blob))
    blob += data[off]
if '# dump end' not in text:
    sys.exit('no "# dump end" (cut short?)')
os.makedirs(sys.argv[2], exist_ok=True)
open(os.path.join(sys.argv[2], '0.bin'), 'wb').write(blob)
open(os.path.join(sys.argv[2], 'names.txt'), 'w').write(m.group(2) + '\n')
print('profile %s "%s": %d bytes' % (m.group(1), m.group(2), len(blob)))
