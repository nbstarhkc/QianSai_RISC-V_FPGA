"""Minimal JTAG liveness probe with a short, bounded timeout."""
from pathlib import Path

from jtag_reload import execute

cmd = 'echo "ID: [read_memory 0xf8100100 32 1]"\nshutdown\n'
print(execute(cmd, Path('logs/probe_jtag_fast.log'), timeout=25))
