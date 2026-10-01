"""P2 acceptance readback: RT_RESULT struct at 0x00F00000."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "RTRES=[read_memory 0x00F00000 32 8]"
echo "FRONT=[read_memory 0xf8100110 32 1]"
echo "UF=[read_memory 0xf8100118 32 1]"
echo "AXIERR=[read_memory 0xf810011c 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_rt.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed, log follows ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
