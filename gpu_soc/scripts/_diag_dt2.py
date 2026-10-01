import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
script = '''
halt
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
echo "FESTAT=[read_memory 0xf8100304 32 1]"
echo "RASTAT=[read_memory 0xf8100204 32 1]"
echo "RATAIL=[read_memory 0xf81002b4 32 1]"
echo "RACOMP=[read_memory 0xf8100264 32 1]"
echo "RAERR=[read_memory 0xf8100268 32 1]"
echo "RA50=[read_memory 0xf8100250 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_dt2.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
