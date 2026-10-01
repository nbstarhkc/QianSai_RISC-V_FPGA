"""Read all 64 element-table entries via the debug bus."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
body = []
for i in range(64):
    body.append(f'write_memory 0xf8100340 32 {i}')
    body.append(f'echo "E{i}=[read_memory 0xf8100344 32 3]"')
script = 'halt
' + '
'.join(body) + '
resume
shutdown
'
log = ROOT / 'logs' / 'diag_all_elems.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))

