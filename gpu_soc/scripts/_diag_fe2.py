"""Frontend hang diagnosis: mailbox, FE status regs, APB readback sanity."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
echo "FESTAT=[read_memory 0xf8100304 32 1]"
echo "FECFG=[read_memory 0xf8100308 32 16]"
echo "FEID=[read_memory 0xf8100300 32 1]"
echo "BLITID=[read_memory 0xf8100200 32 1]"
echo "FEFBN=[read_memory 0xf8100324 32 2]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_fe2.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
