import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
script = '''
halt
echo "STATUS=[read_memory 0xf8100304 32 1]"
echo "CFGN=[read_memory 0xf8100308 32 1]"
echo "PX=[read_memory 0xf810030c 32 1]"
echo "FB=[read_memory 0xf8100324 32 1]"
echo "OUT=[read_memory 0xf8100328 32 1]"
echo "BX=[read_memory 0xf810031c 32 1]"
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_cfg.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
