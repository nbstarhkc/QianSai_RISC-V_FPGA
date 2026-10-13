"""Print the exact textual format OpenOCD uses for read_memory results."""
import sys
from pathlib import Path

from build_firmware import ROOT
from jtag_reload import execute

script = """
set v [read_memory 0x00800000 32 4]
echo "FMT:<$v>"
shutdown
"""

log = execute(script, ROOT / 'logs/probe_fmt.log', timeout=60)
for line in log.splitlines():
    if 'FMT' in line:
        print(line)
sys.exit(0)
