"""Measure rRootage worst-case frames (RRPX peaks) on a chosen title cell.

usage: rr_peaks.py <down s> <right d> <seconds> <name>
  stage = 4*downs + rights   (NORMAL 34 => 8 downs + 2 rights)
"""
import json
import re
import statistics
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board

downs = int(sys.argv[1]) if len(sys.argv) > 1 else 8
rights = int(sys.argv[2]) if len(sys.argv) > 2 else 2
secs = float(sys.argv[3]) if len(sys.argv) > 3 else 45.0
name = sys.argv[4] if len(sys.argv) > 4 else 'rr_peaks'
out = ROOT / 'logs' / name

board = Board('COM22', out.with_suffix('.uart.log'))
try:
    board.pad(0)
    board.send(b'q')
    board.read(1)
    board.wait('GC hub', 15)
    board.send(b'5')
    board.wait('[rr] ready', 30)
    for _ in range(downs):
        board.tap('s')
    for _ in range(rights):
        board.tap('d')
    board.read(0.8)
    board.tap('f')
    board.pad(16)  # hold fire
    text = board.read(secs)
    board.exit('rrootage')
finally:
    board.close()

def parse_kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}

rows = []
for b in re.split(r'(?=RR frame=)', text):
    if not b.startswith('RR frame='):
        continue
    head = parse_kv(b.splitlines()[0])
    fps = re.search(r'rr_fps=([0-9a-fA-F]{8})', b)
    us = re.search(r'RRP us/frame ([^\r\n]+)', b)
    px = re.search(r'RRPX us/worst ([^\r\n]+)', b)
    rrf = re.search(r'RRF us/frame ([^\r\n]+)', b)
    rrd = re.search(r'RRD cmds=(\d+) bbox=(\d+)', b)
    row = {'status': head.get('status'), 'stage': head.get('stage'),
           'bullets': head.get('bullets'),
           'fps': int(fps.group(1), 16) if fps else None}
    if us:
        row['us'] = parse_kv(us.group(1))
    if px:
        row['max'] = parse_kv(px.group(1))
    if rrf:
        row['rrf'] = parse_kv(rrf.group(1))
    if rrd:
        row['cmds'] = int(rrd.group(1))
        row['bbox'] = int(rrd.group(2))
    rows.append(row)

combat = [r for r in rows if r.get('status') == 1 and r.get('max')]
# rank by worst total frame
combat.sort(key=lambda r: r['max'].get('total', 0), reverse=True)
worst = combat[:5] if combat else []
frags = [r.get('rrf', {}).get('frags', 0) for r in combat if 'rrf' in r]


def pct(vals, p):
    if not vals:
        return None
    s = sorted(vals)
    return s[min(len(s) - 1, int(len(s) * p))]


totals = [r['max']['total'] for r in combat if 'total' in r.get('max', {})]
frags_max = [r['max'].get('frags', 0) for r in combat]
cmds_max = [r['max'].get('cmds', 0) for r in combat]
frag_sec_max = [r['max'].get('frag', 0) for r in combat]
bullet_max = [r['max'].get('bullet', 0) for r in combat]
boss_max = [r['max'].get('boss', 0) for r in combat]
foe_max = [r['max'].get('foe', 0) for r in combat]
eng_max = [r['max'].get('engine', 0) for r in combat]

summary = dict(
    stage=combat[0]['stage'] if combat else None,
    n_combat=len(combat),
    total_us=dict(p50=pct(totals, 0.50), p95=pct(totals, 0.95), mx=max(totals) if totals else None),
    frag_sec_us=dict(p50=pct(frag_sec_max, 0.50), p95=pct(frag_sec_max, 0.95), mx=max(frag_sec_max) if frag_sec_max else None),
    bullet_us=dict(p50=pct(bullet_max, 0.50), p95=pct(bullet_max, 0.95), mx=max(bullet_max) if bullet_max else None),
    boss_us=dict(p50=pct(boss_max, 0.50), p95=pct(boss_max, 0.95), mx=max(boss_max) if boss_max else None),
    foe_us=dict(p50=pct(foe_max, 0.50), p95=pct(foe_max, 0.95), mx=max(foe_max) if foe_max else None),
    engine_us=dict(p50=pct(eng_max, 0.50), p95=pct(eng_max, 0.95), mx=max(eng_max) if eng_max else None),
    frags_in_win=dict(p50=pct(frags, 0.50), mx=max(frags) if frags else None),
    frags_max_per_frame=dict(p50=pct(frags_max, 0.50), mx=max(frags_max) if frags_max else None),
    cmds_max_per_frame=dict(p50=pct(cmds_max, 0.50), mx=max(cmds_max) if cmds_max else None),
    worst=[{k: r['max'].get(k) for k in ('total', 'frag', 'bullet', 'boss', 'foe', 'engine', 'frags', 'cmds')}
           | {'fps': r.get('fps'), 'bullets': r.get('bullets')} for r in worst],
)
(out.with_suffix('.json')).write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
print(json.dumps(summary, indent=2))
if not combat:
    raise SystemExit('no combat RRPX samples')
