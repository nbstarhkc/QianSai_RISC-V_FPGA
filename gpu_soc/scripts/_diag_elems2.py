import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
idxs = [3,4,5,7,8,9,10,20,30,40,50,62,63]
body = []
for i in idxs:
    body.append(f'write_memory 0xf8100340 32 {i}')
    body.append(f'echo "E{i}=[read_memory 0xf8100344 32 4]"')
script = 'halt\n' + '\n'.join(body) + '\nresume\nshutdown\n'
log = ROOT / 'logs' / 'diag_elems2.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
