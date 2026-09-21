"""Is the game-center firmware still executing? Sample the PC and mailbox twice."""
from pathlib import Path
from jtag_reload import execute

cmd = r"""resume
sleep 400
halt
echo "PC_A: [reg pc]"
echo "MAIL_A: [read_memory 0xf9007e00 32 2]"
echo "MSTATUS_A: [reg mstatus]"
resume
sleep 400
halt
echo "PC_B: [reg pc]"
echo "MAIL_B: [read_memory 0xf9007e00 32 2]"
echo "SCAN: [read_memory 0xf8100114 32 1]"
echo "BLIT: [read_memory 0xf8100058 32 1]"
echo "V0: [read_memory 0xf8100100 32 1]"
echo "V4: [read_memory 0xf8100104 32 1]"
echo "V8: [read_memory 0xf8100108 32 1]"
echo "VC: [read_memory 0xf810010c 32 1]"
echo "V10: [read_memory 0xf8100110 32 1]"
echo "V18: [read_memory 0xf8100118 32 1]"
echo "V1C: [read_memory 0xf810011c 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/gc_alive.log')))
