"""Same-boot A/B for the SPC1 sprite-geometry constructor ('u' key / spc1_state).

A (spc1_state=1): emit_cell_ang's integer half runs on the CPU's CFU port.
B (spc1_state=0): the software reference path, which is what the probe compares
the hardware against, so B is bit-identical by construction if the probe passed.

Each arm restarts the fixed barrage bench so both see the same workload, and the
first telemetry window after the switch is dropped because it straddles it.

usage: rr_spc1_ab.py [--port COM11] [--seconds 14]
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board  # noqa: E402
from rr_decompose import summarize  # noqa: E402


def arm(board, seconds, label, want=None):
    if want is not None:
        got = None
        for _ in range(2):
            out = board.tap('u')          # toggles spc1_state
            m = re.search(r'spc1_force=(\d)', out)
            got = m.group(1) if m else '?'
            if got == str(want):
                break
        print('  %s: spc1_force=%s (want %d)' % (label, got, want))
    banner = board.tap('y')               # restart the fixed bench
    if 'BENCH start' not in banner:
        board.wait('BENCH start', 5)
    board.pad(16)
    return summarize(board.read(seconds))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default='COM11')
    ap.add_argument('--seconds', type=float, default=14.0)
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/rr_spc1_ab')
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

        result['A_hw'] = arm(board, args.seconds, 'A spc1=hw', want=1)
        result['B_sw'] = arm(board, args.seconds, 'B spc1=sw', want=0)
        result['A2_hw'] = arm(board, args.seconds, 'A2 spc1=hw', want=1)
        try:
            board.exit('rrootage')
        except AssertionError:
            pass
    finally:
        board.close()

    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n',
                                             encoding='utf-8')

    cols = ('total', 'bullet', 'foe', 'boss', 'engine', 'ringwait')
    print('\n%-10s %4s %8s %8s %8s %7s %8s %8s %6s' %
          ('arm', 'win', 'total', 'bullet', 'foe', 'boss', 'engine', 'ringwait', 'fps'))
    for name in ('A_hw', 'B_sw', 'A2_hw'):
        s = result.get(name)
        if not s:
            print('%-10s  (no telemetry)' % name)
            continue
        w = s['worst_us']
        print('%-10s %4d %8s %8s %8s %7s %8s %8s %6s' %
              (name, s['windows'], s['worst_total_us'], w['bullet'], w['foe'],
               w['boss'], w['engine'], w['ringwait'], s['fps']))
    print('\nper-window (worst-frame us):')
    for name in ('A_hw', 'B_sw', 'A2_hw'):
        s = result.get(name)
        if not s:
            continue
        for i, w in enumerate(s['per_window']):
            print('  %-10s win%d bullets=%-5s cmds=%-5s fps=%-3s total=%-7s bullet=%-7s foe=%-7s'
                  % (name, i, w['bullets'], w['cmds'], w['fps'], w['total'], w['bullet'], w['foe']))
    a, b = result.get('A_hw'), result.get('B_sw')
    if a and b:
        ba, bb = a['worst_us']['bullet'], b['worst_us']['bullet']
        print('\nbullet  A(hw)=%s  B(sw)=%s  -> %s us/frame'
              % (ba, bb, (bb - ba) if None not in (ba, bb) else '?'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
