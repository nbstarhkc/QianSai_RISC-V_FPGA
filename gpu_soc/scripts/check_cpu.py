from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "PC: [reg pc]"
echo "M0: [read_memory 0xf9000e00 32 1]"
echo "VIDEO_FB: [read_memory 0xf8100110 32 1]"
echo "SCAN_CNT: [read_memory 0xf8100114 32 1]"
echo "BLIT_ST: [read_memory 0xf8100004 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_cpu.log')))
