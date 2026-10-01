"""Dump ring slots 0..63 (20 words each) to compare descriptor sets."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT
body = []
for s in range(64):
    body.append('echo "S%d=[read_memory 0x%08x 32 20]"' % (s, 0x00E00000 + s * 4096))
script = 'halt\n' + '\n'.join(body) + '\nresume\nshutdown\n'
log = ROOT / 'logs' / 'diag_ring.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== failed ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
