"""Sample the presented framebuffer to tell "no picture" from "gray picture"."""
from pathlib import Path

from jtag_reload import execute

# 640x480x4 front buffer; sample the first row, a middle row and the last row.
cmd = """halt
echo "VID_FRONT: [read_memory 0xf8100110 32 1]"
echo "VID_ST: [read_memory 0xf8100104 32 1]"
echo "ROW0: [read_memory 0x00400000 32 8]"
echo "ROW0B: [read_memory 0x00400080 32 8]"
echo "MID: [read_memory 0x0045a000 32 8]"
echo "LOW: [read_memory 0x004b6000 32 8]"
resume
shutdown
"""

log = execute(cmd, Path('logs/probe_fb.log'), timeout=60)
for line in log.splitlines():
    if line.startswith(('VID_', 'ROW', 'MID', 'LOW')):
        print(line.strip())
