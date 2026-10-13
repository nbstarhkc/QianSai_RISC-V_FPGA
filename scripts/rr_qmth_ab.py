"""Same-boot A/B for the QMTH APB tax ('l' key / bml_use_qmth).

A (bml_use_qmth=1): every BulletML formula mul/div is an 82-cycle APB round trip.
B (bml_use_qmth=0): the software 32x64 path, which qmth_selftest() already proves
bit-identical, so this is purely a cost choice.

The judge is RRBW's cycles-per-node (sub_us / iter): 1,830 today, and the APB tax
is the whole story only if it drops below ~500.

usage: rr_qmth_ab.py [--port COM11] [--out logs/rr_qmth_ab]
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


def kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}


def read_until_report(board, timeout=40.0):
    end = time.monotonic() + timeout
    text = ''
    while time.monotonic() < end:
        text += board.read(0.5)
        if 'RRBW' in text:
            return text
    return text


def parse(text):
    """Worst step per arm: the RRBX/RRBY/RRBW triple sharing the largest bml."""
    best = None
    for m in re.finditer(r'RRBX s(\d+) bml_us=(\d+)[^\r\n]*', text):
        k, bml = int(m.group(1)), int(m.group(2))
        by = re.search(r'RRBY s%d ([^\r\n]*)' % k, text)
        bw = re.search(r'RRBW s%d ([^\r\n]*)' % k, text)
        if not (by and bw):
            continue
        row = dict(kv(by.group(1)), **kv(bw.group(1)))
        row['bml_us'] = bml
        row['cycles_per_node'] = (row.get('sub_us', 0) * 100 // row['iter']) if row.get('iter') else None
        if best is None or bml > best['bml_us']:
            best = row
    return best


def arm(board, label, want=None):
    if want is not None:
        got = None
        for _ in range(2):
            out = board.tap('l')
            m = re.search(r'use_qmth=(\d)', out)
            got = m.group(1) if m else '?'
            if got == str(want):
                break
        print('  %s: use_qmth=%s (want %d)' % (label, got, want), flush=True)
    banner = board.tap('y')
    if 'BENCH start' not in banner:
        board.wait('BENCH start', 5)
    board.pad(16)
    text = read_until_report(board)
    row = parse(text)
    if row:
        row['hash'] = (re.search(r'hash=([0-9a-fA-F]+)', text) or [None, None])[1]
    return row


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default='COM11')
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/rr_qmth_ab')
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
        result['A_qmth'] = arm(board, 'A use_qmth=1', want=1)
        result['B_sw'] = arm(board, 'B use_qmth=0', want=0)
        result['A2_qmth'] = arm(board, 'A2 use_qmth=1', want=1)
        try:
            board.exit('rrootage')
        except AssertionError:
            pass
    finally:
        board.close()

    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n',
                                             encoding='utf-8')
    print('\n%-10s %8s %7s %8s %8s %9s %8s' %
          ('arm', 'bml_us', 'sub_us', 'iter', 'cyc/node', 'n_sub', 'nf'))
    for name in ('A_qmth', 'B_sw', 'A2_qmth'):
        r = result.get(name)
        if not r:
            print('%-10s  (no report)' % name)
            continue
        print('%-10s %8s %7s %8s %8s %9s %8s' %
              (name, r['bml_us'], r.get('sub_us'), r.get('iter'),
               r.get('cycles_per_node'), r.get('n_sub'), r.get('nf')))
    a, b = result.get('A_qmth'), result.get('B_sw')
    if a and b:
        print('\nbml  A(qmth)=%s  B(sw)=%s  -> saved %s us on the worst step'
              % (a['bml_us'], b['bml_us'], a['bml_us'] - b['bml_us']))
        if a.get('cycles_per_node') and b.get('cycles_per_node'):
            print('cycles/node  A=%s  B=%s' % (a['cycles_per_node'], b['cycles_per_node']))
    return 0


if __name__ == '__main__':
    sys.exit(main())
