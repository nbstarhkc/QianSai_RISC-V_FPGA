from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "PC: [reg pc]"
echo "ENG_ID: [read_memory 0xf8100000 32 1]"
echo "ENG_ST: [read_memory 0xf8100004 32 1]"
echo "ENG_QID: [read_memory 0xf8100050 32 1]"
echo "VID_ID: [read_memory 0xf8100100 32 1]"
echo "VID_ST: [read_memory 0xf8100104 32 1]"
echo "VID_FRONT: [read_memory 0xf8100110 32 1]"
echo "VID_FRAMES1: [read_memory 0xf8100114 32 1]"
sleep 1000
echo "VID_FRAMES2: [read_memory 0xf8100114 32 1]"
echo "VID_UF: [read_memory 0xf8100118 32 1]"
echo "VID_AXIERR: [read_memory 0xf810011c 32 1]"
echo "VID_LINES: [read_memory 0xf8100120 32 1]"
echo "VID_MAXCY: [read_memory 0xf8100128 32 1]"
echo "MARKER: [read_memory 0xf9007e00 32 1]"
echo "MCAUSE: [read_memory 0xf9007e04 32 1]"
echo "MEPC: [read_memory 0xf9007e08 32 1]"
echo "CODE_00: [read_memory 0xf9000000 32 4]"
echo "CODE_40: [read_memory 0xf9000040 32 4]"
echo "TRAMP: [read_memory 0xf9001000 32 4]"
echo "TRAMP_80: [read_memory 0xf9001080 32 4]"
echo "APP: [read_memory 0x00800000 32 4]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_state.log')))
