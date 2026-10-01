"""Out region + cfg + element table probes."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "OUT0=[read_memory 0x00E80000 32 12]"
echo "CFG=[read_memory 0xf8100324 32 2]"
echo "STAT=[read_memory 0xf8100304 32 1]"
echo "EV=[read_memory 0xf8100330 32 6]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_fe4.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
