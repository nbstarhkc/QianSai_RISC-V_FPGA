"""Sweep all 40 NORMAL stages and rank worst-frame RRPX totals.

Navigation: title grid is 4 columns; stage k = (k//4) downs + (k%4) rights from 0.
't' returns to title AND toggles dual_sample — press it twice so we land back on
title with dual_sample restored to 1.
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board

SECS = float(sys.argv[1]) if len(sys.argv) > 1 else 6.0
OUTNAME = sys.argv[2] if len(sys.argv) > 2 else 'rr_all_stages'
STAGE0 = int(sys.argv[3]) if len(sys.argv) > 3 else 0
STAGE1 = int(sys.argv[4]) if len(sys.argv) > 4 else 39
out = ROOT / 'logs' / OUTNAME

def parse_kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}

def grab_stage(board, stg, secs):
    # reset to title (also flips dual_sample twice → back to 1)
    board.tap('t')
    board.read(0.3)
    board.tap('t')
    board.read(0.4)
    for _ in range(stg // 4):
        board.tap('s')
    for _ in range(stg % 4):
        board.tap('d')
    board.read(0.4)
    board.tap('f')
    board.pad(16)
    text = board.read(secs)
    board.send(b'*\x00')  # release fire
    rows = []
    for b in re.split(r'(?=RRPX us/worst)', text):
        if not b.startswith('RRPX us/worst'):
            continue
        row = parse_kv(b.splitlines()[0])
        rows.append(row)
    # correlate with nearby fps/frag if present in the same chunk
    fps = re.findall(r'rr_fps=([0-9a-fA-F]{8})', text)
    combat = 1 if re.search(r'status=1 ', text) else 0
    if not rows:
        return dict(stage=stg, n=0, combat=combat)
    worst = max(rows, key=lambda r: r.get('total', 0))
    return dict(stage=stg, n=len(rows), combat=combat,
                total=worst.get('total'), other=worst.get('other'),
                boss=worst.get('boss'), bullet=worst.get('bullet'),
                frag=worst.get('frag'), foe=worst.get('foe'),
                engine=worst.get('engine'), ringwait=worst.get('ringwait'),
                cmds=worst.get('cmds'), frags=worst.get('frags'),
                fps_last=int(fps[-1], 16) if fps else None)

board = Board('COM22', (out.with_suffix('.uart.log')))
results = []
try:
    board.pad(0)
    board.send(b'q')
    board.read(1)
    board.wait('GC hub', 15)
    board.send(b'5')
    board.wait('[rr] ready', 30)
    for stg in range(STAGE0, STAGE1 + 1):
        rec = grab_stage(board, stg, SECS)
        results.append(rec)
        print(f"stage {stg:2d} total={rec.get('total')} other={rec.get('other')} "
              f"boss={rec.get('boss')} bullet={rec.get('bullet')} frag={rec.get('frag')} "
              f"cmds={rec.get('cmds')} frags={rec.get('frags')} combat={rec.get('combat')}",
              flush=True)
    board.tap('t')
    board.read(0.3)
    board.tap('t')
    board.exit('rrootage')
finally:
    board.close()

results.sort(key=lambda r: r.get('total') or 0, reverse=True)
summary = dict(secs_per_stage=SECS, range=[STAGE0, STAGE1],
               top=results[:15], all=results)
(out.with_suffix('.json')).write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
print('--- top 10 worst ---')
for r in results[:10]:
    print(r)
