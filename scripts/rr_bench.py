"""Fixed bullet-storm bench: enter rRootage, press 'y', sample RRBN/RRPX.

usage: rr_bench.py <seconds> <name>     (RR_PORT overrides the serial port)
"""
import json
import os
import re
import statistics
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0
name = sys.argv[2] if len(sys.argv) > 2 else 'rr_bench'
out = ROOT / 'logs' / name

board = Board(os.environ.get('RR_PORT', 'COM22'), out.with_suffix('.uart.log'))
try:
    board.pad(0)
    board.send(b'q')
    board.read(1)
    board.wait('GC hub', 15)
    board.send(b'5')
    board.wait('[rr] ready', 30)
    board.read(0.5)
    board.send(b'y')  # fixed storm
    board.wait('BENCH start', 5)
    board.pad(16)  # hold fire (bench also forces shoot)
    text = board.read(secs)
    board.send(b'y')  # report RRBN
    text += board.read(2.5)
    board.exit('rrootage')
finally:
    board.close()

out.with_suffix('.txt').write_text(text, encoding='utf-8', errors='replace')


def parse_kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}


rrbn = {}
for m in re.finditer(r'RRBN ([^\r\n]+)', text):
    rrbn = parse_kv(m.group(1))
    raw = m.group(1)
    hm = re.search(r'hash=([0-9a-fA-F]{16})', raw)
    if hm:
        rrbn['hash'] = hm.group(1)

rows = []
for b in re.split(r'(?=RR frame=)', text):
    if not b.startswith('RR frame='):
        continue
    px = re.search(r'RRPX us/worst ([^\r\n]+)', b)
    us = re.search(r'RRP us/frame ([^\r\n]+)', b)
    head = parse_kv(b.splitlines()[0])
    row = {'status': head.get('status'), 'bullets': head.get('bullets')}
    if px:
        row['max'] = parse_kv(px.group(1))
    if us:
        row['us'] = parse_kv(us.group(1))
    rows.append(row)

combat = [r for r in rows if r.get('max')]
combat.sort(key=lambda r: r['max'].get('total', 0), reverse=True)
worst = combat[:5]
foes = [r['max'].get('foe', 0) for r in combat]
tots = [r['max'].get('total', 0) for r in combat]


def w3(vals):
    if not vals:
        return None
    s = sorted(vals, reverse=True)
    return sum(s[:3]) // 3


summary = {
    'rrbn': rrbn,
    'n_reports': len(combat),
    'total_w3': w3(tots),
    'foe_w3': w3(foes),
    'total_mx': max(tots) if tots else None,
    'foe_mx': max(foes) if foes else None,
    'worst': [{k: r['max'].get(k) for k in ('total', 'foe', 'bullet', 'boss', 'frag', 'engine')}
              | {'bullets': r.get('bullets')} for r in worst],
}
(out.with_suffix('.json')).write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
print(json.dumps(summary, indent=2))
if not rrbn:
    raise SystemExit('no RRBN line')
