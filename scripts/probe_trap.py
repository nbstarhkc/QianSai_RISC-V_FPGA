"""Read the trap record and the faulting instruction context."""
from pathlib import Path

from jtag_reload import execute

cmd = '''
halt
echo "PC: [reg pc]"
echo "MAIL0: [read_memory 0xf9007e00 32 4]"
echo "DICT: [read_memory 0x00c76be8 32 8]"
echo "TRAPHANDLER: [read_memory 0x008000e0 32 12]"
echo "FRAMES_A: [read_memory 0xf8100114 32 1]"
sleep 2000
echo "FRAMES_B: [read_memory 0xf8100114 32 1]"
echo "PC2: [reg pc]"
resume
shutdown
'''
print(execute(cmd, Path('logs/probe_trap.log'), timeout=60))
