"""读侧防饿死修复的板级验证：两次快照之间计数器必须前进（不死锁）。

读取（地址来自 firmware/build/blit.map，2026-10-01 构建）：
  g_el_calls  0x00cb0fa0 / g_el_frames 0x00cb0fa4 / g_el_emitted 0x00cb0fa8
  g_bp_submit 0x0203aa58 / g_bp_geom   0x0203aa5c / g_bp_total   0x0203aa60
  FESTAT 0xf8100304（expand 状态，死锁时=0）/ RASTAT 0xf8100204
  MAILBOX 0xf9007e00
"""
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "EL=[read_memory 0x00cb0fa0 32 3]"
echo "BP=[read_memory 0x0203aa58 32 3]"
echo "FESTAT=[read_memory 0xf8100304 32 1]"
echo "RASTAT=[read_memory 0xf8100204 32 1]"
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
resume
shutdown
'''

n = sys.argv[1] if len(sys.argv) > 1 else time.strftime('%H%M%S')
try:
    print(execute(SCRIPT, ROOT / 'logs' / f'antistarve_{n}.log'))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(ROOT / 'logs' / f'antistarve_{n}.log').read_text(encoding='utf-8', errors='replace'))
