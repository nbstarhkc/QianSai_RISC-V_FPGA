"""Track the scanout front-buffer register across several live frames."""
from pathlib import Path

from jtag_reload import execute

body = []
for i in range(8):
    body.append('halt')
    body.append('echo "S%d_FRONT: [read_memory 0xf8100110 32 1] S%d_FR: [read_memory 0xf8100114 32 1] S%d_PC: [reg pc]"' % (i, i, i))
    body.append('resume')
    body.append('sleep 120')

log = execute('\n'.join(body) + '\nshutdown\n', Path('logs/probe_front.log'), timeout=120)
for line in log.splitlines():
    if '_FRONT' in line:
        print(line.strip())
