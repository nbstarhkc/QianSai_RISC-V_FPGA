from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "FB0 Header: [read_memory 0x00100000 32 8]"
echo "FB0 Banner: [read_memory 0x001000a0 32 8]"
echo "FB0 Cards:  [read_memory 0x00130000 32 8]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_fb.log')))
