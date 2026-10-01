"""Sparse whole-image comparison: sample every 64 KiB of the DDR app image."""
from pathlib import Path

from build_firmware import ROOT
from jtag_reload import execute

APP = 0x00800000
IMAGE = ROOT / 'firmware/build/blit.bin'
data = IMAGE.read_bytes()

step = 0x10000
addrs = list(range(0, len(data), step))
lines = ['halt']
for off in addrs:
    lines.append('echo "S %08x [read_memory 0x%08x 32 4]"' % (off, APP + off))
lines.append('resume')
lines.append('shutdown')

log = execute('\n'.join(lines) + '\n', Path('logs/diag_ddr_map.log'), timeout=300)
print(log)

bad = []
for off in addrs:
    key = 'S %08x ' % off
    line = next((l for l in log.splitlines() if key in l), None)
    if line is None:
        bad.append((off, 'missing'))
        continue
    got = [int(t, 16) for t in line.split()[2:6]]
    want = [int.from_bytes(data[off + 4 * i: off + 4 * i + 4], 'little') for i in range(4)]
    if got != want:
        bad.append((off, ' '.join('%08x' % v for v in got)))

print('sampled', len(addrs), 'bad', len(bad))
for off, detail in bad:
    print('%08x  %s' % (off, detail))
