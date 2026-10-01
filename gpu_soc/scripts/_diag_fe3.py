"""Debug-bus write+readback of frontend cfg_n (0xf8100308)."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
write_memory 0xf8100308 32 100
echo "AFTER_WR=[read_memory 0xf8100308 32 2]"
echo "ID=[read_memory 0xf8100300 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_fe3.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
