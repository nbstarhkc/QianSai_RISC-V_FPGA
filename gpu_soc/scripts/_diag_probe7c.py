"""冻结现场采样:前端 0x7c 写路径探针 + 状态/计数器。"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "PROBE=[read_memory 0xf810087c 32 1]"
echo "FESTAT=[read_memory 0xf8100804 32 1]"
echo "FEEMIT=[read_memory 0xf8100834 32 1]"
echo "SLOTB=[read_memory 0xf810083c 32 1]"
echo "BLST=[read_memory 0xf8100004 32 1]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
echo "PC=[reg pc]"
resume
shutdown
'''

try:
    print(execute(SCRIPT, ROOT / 'logs' / 'probe_wedge.log'))
except RuntimeError as exc:
    print('=== execute failed ===')
    print((ROOT / 'logs' / 'probe_wedge.log').read_text(encoding='utf-8', errors='replace'))
