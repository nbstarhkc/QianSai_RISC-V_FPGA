from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "V0: [read_memory 0xf8100100 32 1]"
echo "V4: [read_memory 0xf8100104 32 1]"
echo "V8: [read_memory 0xf8100108 32 1]"
echo "V10: [read_memory 0xf8100110 32 1]"
echo "V14: [read_memory 0xf8100114 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_v.log')))
