"""Sample several DDR offsets and compare against the built image."""
from pathlib import Path
import re

from build_firmware import ROOT
from jtag_reload import execute

IMAGE = ROOT / 'firmware/build/blit.bin'
data = IMAGE.read_bytes()

offsets = [0x0, 0x400, 0x10000, 0x100000, 0x200000, 0x400000, 0x4A5B00, 0x4A5B80]
lines = ['halt']
for off in offsets:
    lines.append('echo "SAMPLE_%07x: [read_memory 0x%08x 32 8]"' % (off, 0x00800000 + off))
lines.append('echo "PC: [reg pc]"')
lines.append('resume')
lines.append('shutdown')

log = execute('\n'.join(lines) + '\n', Path('logs/diag_ddr_scan.log'))
print(log)

for off in offsets:
    m = re.search(r'SAMPLE_%07x: ((?:0x[0-9a-f]{8} ?){8})' % off, log)
    if not m:
        print('%#010x  MISSING' % off)
        continue
    got = [int(t, 16) for t in m.group(1).split()]
    want = [int.from_bytes(data[off + 4 * i: off + 4 * i + 4], 'little') for i in range(8)]
    ok = 'MATCH' if got == want else 'DIFF'
    print('%#010x  %s' % (off, ok))
    if got != want:
        print('   board:', ' '.join('%08x' % v for v in got))
        print('   image:', ' '.join('%08x' % v for v in want))
