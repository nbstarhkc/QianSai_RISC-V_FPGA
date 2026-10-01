"""P4 data-plane result readback (DT_RESULT at 0x00F00100)."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
script = '''
halt
echo "DTRES=[read_memory 0x00F00100 32 8]"
echo "UF=[read_memory 0xf8100118 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_dt.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
