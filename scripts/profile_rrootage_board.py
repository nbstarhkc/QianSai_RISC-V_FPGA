"""Measure stage 0 NORMAL with held fire; retain UART and return to the hub."""
import argparse
import json
from pathlib import Path
import re
import statistics

from test_all_games_board import Board, ROOT


def summarize(text):
    rows = []
    for block in re.split(r'(?=RR frame=)', text):
        if not block.startswith('RR frame='):
            continue
        row = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', block.splitlines()[0])}
        fps = re.search(r'rr_fps=([0-9a-fA-F]{8})', block)
        profile = re.search(r'RRP us/frame ([^\r\n]+)', block)
        if fps:
            row['fps'] = int(fps[1], 16)
        if profile:
            row['us_per_frame'] = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', profile[1])}
        rows.append(row)
    combat = [r['fps'] for r in rows if r['status'] == 1 and r.get('fps', 0) > 0]
    assert combat, 'No combat frame-rate samples'
    return dict(combat_fps=dict(samples=len(combat), minimum=min(combat),
                               median=statistics.median(combat), maximum=max(combat)), rows=rows)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--seconds', type=float, default=35)
    ap.add_argument('--out', type=Path, default=ROOT/'logs/rr_fpu_profile')
    args = ap.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    uart = args.out.with_suffix('.uart.log')
    board = Board(args.port, uart)
    try:
        board.pad(0)
        board.wait('GC hub', 6)
        board.send(b'5')
        board.wait('[rr] ready', 30)
        board.tap('f')
        board.pad(16)
        board.read(args.seconds)
        board.exit('rrootage')
    finally:
        board.close()
    result = summarize(uart.read_text(encoding='utf-8'))
    result.update(seconds=args.seconds, status='PASS')
    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
    print(json.dumps(result['combat_fps']), flush=True)


if __name__ == '__main__':
    main()
