"""P3 acceptance readback: RT_RESULT block 1 (raster) + block 2 (frontend)."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "RTRES=[read_memory 0x00F00000 32 8]"
echo "FERES=[read_memory 0x00F00020 32 8]"
echo "MARK=[read_memory 0x00F00050 32 4]"
echo "UF=[read_memory 0xf8100118 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_fe.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
