"""Same-boot A/B for the frame-flip timing change ('z' key / frame_defer_flip).

A (frame_defer_flip=1, default): the vblank latch of the previous flip is
confirmed in frame_pipeline_begin(), i.e. after the next frame's logic phase.
B (frame_defer_flip=0): confirmed at the end of frame_pipeline_submit, which is
the original order and exposes the whole latch latency as the "drain" bucket.

Each arm restarts the fixed barrage bench so both see the same workload, and the
first telemetry window after the switch is dropped because it straddles it.

usage: rr_flip_ab.py [--port COM11] [--seconds 14]
"""
import argparse
import json
import re
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board  # noqa: E402
from rr_decompose import summarize  # noqa: E402


def arm(board, seconds, label, flip=None):
    if flip is not None:
        out = board.tap('z')          # toggles frame_defer_flip
        m = re.search(r'defer_flip=(\d)', out)
        got = m.group(1) if m else '?'
        if got != str(flip):
            # not the expected state; toggle once more
            out = board.tap('z')
            m = re.search(r'defer_flip=(\d)', out)
            got = m.group(1) if m else '?'
        print('  %s: defer_flip=%s (want %d)' % (label, got, flip))
    banner = board.tap('y')           # restart the fixed bench
    if 'BENCH start' not in banner:
        board.wait('BENCH start', 5)
    board.pad(16)
    return summarize(board.read(seconds))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default='COM11')
    ap.add_argument('--seconds', type=float, default=14.0)
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/rr_flip_ab')
    args = ap.parse_args()

    board = Board(args.port, args.out.with_suffix('.uart.log'))
    result = {}
    try:
        board.pad(0)
        board.send(b'q')
        board.read(1)
        board.wait('GC hub', 15)
        board.send(b'5')
        board.wait('[rr] ready', 30)
        board.tap('y')
        board.pad(16)
        board.read(2.0)

        result['A_defer'] = arm(board, args.seconds, 'A defer(at frame start)', flip=1)
        result['B_submit'] = arm(board, args.seconds, 'B wait(at submit)', flip=0)
        result['A2_defer'] = arm(board, args.seconds, 'A2 defer again', flip=1)
        try:
            board.exit('rrootage')
        except AssertionError:
            pass                      # measurement is already complete
    finally:
        board.close()

    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n',
                                             encoding='utf-8')

    cols = ('total', 'drain', 'foe', 'bullet', 'boss', 'engine', 'ringwait')
    print('\n%-12s %4s %8s %8s %7s %8s %7s %7s %7s %6s' %
          ('arm', 'win', 'total', 'drain', 'foe', 'bullet', 'boss', 'engine', 'ringwait', 'fps'))
    for name in ('A_defer', 'B_submit', 'A2_defer'):
        s = result.get(name)
        if not s:
            print('%-12s  (no telemetry)' % name)
            continue
        w = s['worst_us']
        print('%-12s %4d %8s %8s %7s %8s %7s %7s %7s %6s' %
              (name, s['windows'], s['worst_total_us'], w['drain'], w['foe'],
               w['bullet'], w['boss'], w['engine'], w['ringwait'], s['fps']))

    print('\nper-window (worst-frame us):')
    for name in ('A_defer', 'B_submit', 'A2_defer'):
        s = result.get(name)
        if not s:
            continue
        for i, w in enumerate(s['per_window']):
            print('  %-12s win%d bullets=%-5s cmds=%-5s fps=%-3s total=%-7s drain=%-6s'
                  % (name, i, w['bullets'], w['cmds'], w['fps'], w['total'], w['drain']))

    a, b = result.get('A_defer'), result.get('B_submit')
    if a and b:
        da = a['worst_us']['drain']
        db = b['worst_us']['drain']
        print('\ndrain  A(defer)=%s  B(submit)=%s  -> saved %s us/frame'
              % (da, db, (db - da) if None not in (da, db) else '?'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
