"""Summarise a dev.py UART capture by burst cap (or just overall).

The firmware prints one fixed-format report per 60-frame phase. Grouping those
reports by the live burst cap is what turns a single 150 s sweep into a
cap-by-cap comparison, which is the only honest way to choose the cap: the
earlier "long bursts starve the scanout" rule was measured at 1080p, whose
scanout read is 2.25x the 720p read, so it had to be re-measured rather than
inherited. Prints averages per cap plus the worst case seen.
"""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parent.parent
path = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'logs' / 'dev_uart.log'
txt = path.read_text(encoding='utf-8', errors='replace')

FIELDS = {
    'nen': r'nen=([0-9a-f]{8})',
    'nbg': r'nbg=([0-9a-f]{8})',
    'bg': r'bg=([0-9a-f]{8})',
    'enemy': r'enemy=([0-9a-f]{8})',
    'copy': r'copy=([0-9a-f]{8})',
    'load': r'load=([0-9a-f]{8})',
    'peak': r' peak=([0-9a-f]{8})',
    'fdrop': r' fdrop=([0-9a-f]{8})',
    'scd': r' sc_delta=([0-9a-f]{8})',
    'uf': r'underflow=([0-9a-f]{8})',
    'ax': r'axi_errors=([0-9a-f]{8})',
    'cap': r'cap=([0-9a-f]{8})',
    'alive': r'alive=([0-9a-f]{8})',
}

recs = re.findall(r'HW fps=([0-9a-f]{8})(.*?)(?=HW fps=|$)', txt, re.S)
rows = []
for fps, body in recs:
    if not re.search(r'nen=', body):
        continue
    r = {'fps': int(fps, 16)}
    for k, pat in FIELDS.items():
        m = re.search(pat, body)
        r[k] = int(m.group(1), 16) if m else 0
    rows.append(r)

if not rows:
    print('no phase reports found in %s' % path)
    raise SystemExit(1)

print('%d phase reports from %s' % (len(rows), path.name))
caps = sorted(set(r['cap'] for r in rows))
print('caps seen: %s' % caps)
hdr = ' %-6s %4s %5s %5s %5s %9s %9s %9s %9s %5s'
print(hdr % ('cap', 'n', 'fps', 'alive', 'nen', 'bg', 'enemy', 'copy', 'load', 'uf'))
for cap in caps:
    sel = [r for r in rows if r['cap'] == cap]
    avg = lambda k: sum(r[k] for r in sel) // len(sel)
    print(' %-6d %4d %5d %5d %5d %9d %9d %9d %9d %5d'
          % (cap, len(sel), avg('fps'), avg('alive'), avg('nen'), avg('bg'),
             avg('enemy'), avg('copy'), avg('load'), max(r['uf'] for r in sel)))
print('\nworst frame rate overall: %d fps' % min(r['fps'] for r in rows))
print('max entities: %d   max enemies: %d'
      % (max(r['alive'] for r in rows), max(r['nen'] for r in rows)))
print('peak per-frame work: avg %d (%.0f%% of frame), max %d (%.0f%% of frame)'
      % (sum(r['peak'] for r in rows) // len(rows),
         sum(r['peak'] for r in rows) / len(rows) / 1666667.0 * 100,
         max(r['peak'] for r in rows), max(r['peak'] for r in rows) / 1666667.0 * 100))
print('dropped frames: total %d over %d phases (max %d in one phase)'
      % (sum(r['fdrop'] for r in rows), len(rows), max(r['fdrop'] for r in rows)))
print('scanout vsyncs/phase: min %d max %d' % (min(r['scd'] for r in rows if r['scd']),
                                               max(r['scd'] for r in rows)))
print('total underflow lines: %d   total axi_errors: %d'
      % (sum(r['uf'] for r in rows), sum(r['ax'] for r in rows)))
