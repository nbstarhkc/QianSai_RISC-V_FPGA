"""Where did the frontend's 42 descriptor writes land? Sweep candidates."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "ZERO=[read_memory 0x00000000 32 4]"
echo "E8=[read_memory 0x00E80000 32 4]"
echo "E8B=[read_memory 0x00E80050 32 4]"
echo "FB2W=[read_memory 0x00400000 32 4]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_fe5.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
