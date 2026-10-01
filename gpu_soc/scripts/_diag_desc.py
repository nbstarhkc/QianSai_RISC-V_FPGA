"""Dump the frontend descriptor stream (55 x 80 B) from DDR."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
body = []
for i in range(11):
    a = 0x00E80000 + i * 400
    body.append(f'echo "W{i}=[read_memory 0x{a:08x} 32 100]"')
script = 'halt\n' + '\n'.join(body) + '\nresume\nshutdown\n'
log = ROOT / 'logs' / 'diag_desc.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
