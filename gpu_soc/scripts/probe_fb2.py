"""Sample the live front buffer at 0x00200000 (triple-buffer slot A)."""
from pathlib import Path

from jtag_reload import execute

cmd = """halt
echo "FRONT: [read_memory 0xf8100110 32 1]"
echo "F0: [read_memory 0x00200000 32 8]"
echo "F1: [read_memory 0x00200200 32 8]"
echo "F2: [read_memory 0x0025a000 32 8]"
echo "F3: [read_memory 0x002b6000 32 8]"
resume
shutdown
"""

log = execute(cmd, Path('logs/probe_fb2.log'), timeout=60)
for line in log.splitlines():
    if line.startswith('F'):
        print(line.strip())
