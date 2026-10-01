from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "APP_HDR: [read_memory 0x00800000 32 8]"
echo "SCRATCH_W: [write_memory 0x00c00000 32 {0xdeadbeef 0x12345678 0xa5a5a5a5 0x0badf00d}]"
echo "SCRATCH_R: [read_memory 0x00c00000 32 4]"
echo "FB0_HDR: [read_memory 0x00100000 32 4]"
echo "TRAMP_R: [read_memory 0xf9001000 32 4]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_ddr.log')))
