"""读 CPU PC 与关键游戏状态,判断 15 帧后停在何处。"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "PC=[reg pc]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
echo "FESTAT=[read_memory 0xf8100304 32 1]"
echo "RASTAT=[read_memory 0xf8100204 32 1]"
echo "RATAIL=[read_memory 0xf81002b4 32 1]"
echo "RACOMP=[read_memory 0xf8100264 32 1]"
echo "RAERR=[read_memory 0xf8100268 32 1]"
echo "FEEMIT=[read_memory 0xf8100334 32 1]"
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
resume
shutdown
'''

try:
    print(execute(SCRIPT, ROOT / 'logs' / 'antistarve_pc.log'))
except RuntimeError as exc:
    print('=== execute failed ===')
    print((ROOT / 'logs' / 'antistarve_pc.log').read_text(encoding='utf-8', errors='replace'))
