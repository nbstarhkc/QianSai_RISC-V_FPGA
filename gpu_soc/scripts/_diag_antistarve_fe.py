"""读真正的前端 APB 窗口(0xf8100800+):status bit10=expand done,0x34=emitted。
注意:0xf81003xx 是旧槽位(前端挪到 0x08 之前的残留映射),不是本前端。"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "FEID=[read_memory 0xf8100800 32 1]"
echo "FESTAT=[read_memory 0xf8100804 32 1]"
echo "FECFGN=[read_memory 0xf8100808 32 1]"
echo "FECFGFB=[read_memory 0xf8100824 32 1]"
echo "FECFGOUT=[read_memory 0xf8100828 32 1]"
echo "FEEMIT=[read_memory 0xf8100834 32 1]"
echo "DFLAGS=[read_memory 0xf8100838 32 1]"
echo "SLOTBASE=[read_memory 0xf810083c 32 1]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
resume
shutdown
'''

try:
    print(execute(SCRIPT, ROOT / 'logs' / 'antistarve_fe.log'))
except RuntimeError as exc:
    print('=== execute failed ===')
    print((ROOT / 'logs' / 'antistarve_fe.log').read_text(encoding='utf-8', errors='replace'))
