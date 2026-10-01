"""Load the DDR application image as bounded slice files.

OpenOCD's load_image with min_addr/max_addr returns success without writing a
single word on this VexRiscv debug bridge, so each 64 KiB slice is written to a
small file and loaded with the plain two-argument form.
"""
import os
from pathlib import Path

from build_firmware import ROOT, BUILD, APP_BASE
from jtag_reload import execute

IMAGE = BUILD / 'blit.bin'
CHUNK = int(os.environ.get('SOC_DDR_CHUNK', str(64 * 1024)), 0)
SLICES = ROOT / 'logs/slices'

data = IMAGE.read_bytes()
SLICES.mkdir(parents=True, exist_ok=True)

loads = []
for off in range(0, len(data), CHUNK):
    blob = data[off:off + CHUNK]
    path = SLICES / ('%08x.bin' % off)
    if not path.exists() or path.read_bytes() != blob:
        path.write_bytes(blob)
    loads.append('load_image {%s} 0x%08x bin' % (path.as_posix(), APP_BASE + off))

samples = [0, 0x10000, 0x200000, 0x400000, 0x420000, 0x440000, 0x480000, len(data) - 64]
probe = ['echo "V %08x [read_memory 0x%08x 32 4]"' % (o, APP_BASE + o) for o in samples]

trampoline = (BUILD / 'reload.bin').as_posix()
script = """
halt
load_image {%s} 0xf9001000 bin
resume 0xf9001000
sleep 10
halt
set marker [lindex [read_memory 0xf9007e00 32 1] 0]
if {$marker != 0xcac40001} { error "cache flush trampoline did not run" }
%s
%s
resume 0xf9001080
shutdown
""" % (trampoline, '\n'.join(loads), '\n'.join(probe))

log = execute(script, Path('logs/load_slices.log'), timeout=900)
print(log[-4000:])

for off in samples:
    line = next((l for l in log.splitlines() if l.startswith('V %08x ' % off)), None)
    want = data[off:off + 16]
    wantv = [int.from_bytes(want[4 * i:4 * i + 4], 'little') for i in range(4)]
    if line is None:
        print('%08x MISSING' % off)
        continue
    got = [int(t, 16) for t in line.split()[2:6]]
    print('%08x %s' % (off, 'MATCH' if got == wantv else 'DIFF %s' % ' '.join('%08x' % v for v in got)))
