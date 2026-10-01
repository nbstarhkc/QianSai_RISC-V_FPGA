"""正确 APB 窗口重读:光栅 0xf8100004(busy/done/error)、0x2c cycles、0x30 pixels;
前端 0xf8100804 status / 0x834 x_out_cnt。两次读看光栅 cycles 是否还在走。"""
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "BLTID=[read_memory 0xf8100000 32 1]"
echo "BLST=[read_memory 0xf8100004 32 1]"
echo "BLCYC=[read_memory 0xf810002c 32 1]"
echo "BLPIX=[read_memory 0xf8100030 32 1]"
echo "FESTAT=[read_memory 0xf8100804 32 1]"
echo "FEEMIT=[read_memory 0xf8100834 32 1]"
echo "SLOTB=[read_memory 0xf810083c 32 1]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
resume
shutdown
'''

for tag in ('a', 'b'):
    try:
        print(execute(SCRIPT, ROOT / 'logs' / f'wedge_{tag}.log'))
    except RuntimeError as exc:
        print('=== failed', tag, '===')
        print((ROOT / 'logs' / f'wedge_{tag}.log').read_text(encoding='utf-8', errors='replace'))
    if tag == 'a':
        time.sleep(3)
