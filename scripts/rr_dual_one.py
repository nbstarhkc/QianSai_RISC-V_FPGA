"""Collect one combat window and print PER1 dual-sampler metrics."""
import json, re, statistics, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board

mode = sys.argv[1]  # 'on' or 'off'
rights = int(sys.argv[2]) if len(sys.argv) > 2 else 34
secs = float(sys.argv[3]) if len(sys.argv) > 3 else 14.0
name = sys.argv[4] if len(sys.argv) > 4 else f'rr_dual_{mode}'
out = ROOT / 'logs' / name
board = Board('COM22', out.with_suffix('.uart.log'))
try:
    board.pad(0); board.send(b'q'); board.read(1)
    board.wait('GC hub', 15); board.send(b'5'); board.wait('[rr] ready', 30)
    if mode == 'off':
        print(board.tap('t'))
        board.read(0.4)
    for _ in range(rights):
        board.tap('d')
    board.read(0.8)
    board.tap('f'); board.pad(16)
    text = board.read(secs)
    board.exit('rrootage')
finally:
    board.close()
rows = []
for b in re.split(r'(?=RR frame=)', text):
    if not b.startswith('RR frame='):
        continue
    head = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', b.splitlines()[0])}
    if head.get('status') != 1:
        continue
    fps = re.search(r'rr_fps=([0-9a-fA-F]{8})', b)
    prof = re.search(r'RRP us/frame ([^\r\n]+)', b)
    rrp1 = re.search(r'RRP1 ticks=(\d+)([^\n]*)', b)
    if not (fps and prof):
        continue
    us = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', prof.group(1))}
    row = {'fps': int(fps.group(1), 16), 'stage': head.get('stage'), 'us': us}
    if rrp1:
        vals = [int(x, 16) for x in rrp1.group(2).split()]
        if len(vals) >= 8:
            row.update(p00=vals[0], p01=vals[1], p02=vals[2], p07=vals[7])
    rows.append(row)

def med(key, sub=None):
    if sub:
        vals = [r['us'][sub] for r in rows if 'us' in r and sub in r['us']]
    else:
        vals = [r[key] for r in rows if key in r]
    return statistics.median(vals) if vals else None

result = dict(mode=mode, n=len(rows), fps=med('fps'),
              engine=med('us','engine'), boss=med('us','boss'),
              bullet=med('us','bullet'), foe=med('us','foe'),
              ringwait=med('us','ringwait'),
              p00=med('p00'), p01=med('p01'), p02=med('p02'), p07=med('p07'),
              stage=rows[0]['stage'] if rows else None,
              p01_frac=(med('p01')/med('p00') if med('p01') and med('p00') else None))
out.with_suffix('.json').write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
print(json.dumps(result, indent=2))
if not rows:
    raise SystemExit(1)
