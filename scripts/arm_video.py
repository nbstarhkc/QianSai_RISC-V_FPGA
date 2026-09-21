from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "BEFORE V4: [read_memory 0xf8100104 32 1]"
write_memory 0xf8100108 32 {0x00100000}
write_memory 0xf810010c 32 {0x00000001}
sleep 20
echo "AFTER V4: [read_memory 0xf8100104 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_arm.log')))
