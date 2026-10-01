"""Sample the debug mailbox and video counters while the application runs."""
from pathlib import Path

from jtag_reload import execute

cmd = """halt
echo "PC_A: [reg pc]"
echo "MB0_A: [read_memory 0xf9007e00 32 1]"
echo "MB1_A: [read_memory 0xf9007e04 32 1]"
echo "MB2_A: [read_memory 0xf9007e08 32 1]"
echo "MB3_A: [read_memory 0xf9007e0c 32 1]"
echo "FR_A: [read_memory 0xf8100114 32 1]"
resume
sleep 2000
halt
echo "PC_B: [reg pc]"
echo "MB0_B: [read_memory 0xf9007e00 32 1]"
echo "MB1_B: [read_memory 0xf9007e04 32 1]"
echo "MB2_B: [read_memory 0xf9007e08 32 1]"
echo "MB3_B: [read_memory 0xf9007e0c 32 1]"
echo "FR_B: [read_memory 0xf8100114 32 1]"
echo "UF: [read_memory 0xf8100118 32 1]"
echo "AXIERR: [read_memory 0xf810011c 32 1]"
resume
shutdown
"""

log = execute(cmd, Path('logs/probe_mailbox.log'), timeout=120)
for line in log.splitlines():
    if any(line.startswith(k) for k in ('PC_', 'MB', 'FR_', 'UF:', 'AXIERR:')):
        print(line.strip())
