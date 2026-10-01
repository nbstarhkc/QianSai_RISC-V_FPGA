"""Dump blit_dma cfg registers (holds the faulted command) + ring slot 3."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "CFG0=[read_memory 0xf8100200 32 24]"
echo "AFF=[read_memory 0xf8100270 32 10]"
echo "STAT=[read_memory 0xf8100204 32 1]"
echo "RING3=[read_memory 0x00E03000 32 20]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_rt2.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
