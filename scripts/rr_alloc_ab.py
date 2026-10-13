"""Same-boot A/B for the foe slot allocator ('h' key): bitmap vs byte walk.

Three arms inside ONE boot: bitmap -> byte walk -> bitmap. Cross-boot frame
numbers drift (steps-per-frame is wall-clock fed), so only a same-boot A/B can
attribute the frame delta. The RRBN load hash must match across arms.

usage: rr_alloc_ab.py [arm_seconds]      (RR_PORT overrides the serial port)
"""
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from test_all_games_board import Board

out = ROOT / 'logs' / 'rr_alloc_ab'
board = Board(os.environ.get('RR_PORT', 'COM22'), out.with_suffix('.uart.log'))
text = ''


def arm(tag, toggle):
    """toggle: press 'h' first (True) or not (False). Returns that arm's text."""
    global text
    if toggle:
        board.send(b'h')
        text += board.read(1.5)
    board.send(b'y')
    t = board.wait('BENCH start', 15)
    text += t
    t = board.wait('RRBZ', 240)      # RRBZ is the last line of the report block
    text += t
    t = board.read(1.0)
    text += t
    Path(str(out) + '.' + tag + '.txt').write_text(t, encoding='utf-8', errors='replace')
    return t


try:
    board.pad(0)
    board.send(b'q')
    board.read(1)
    text += board.wait('GC hub', 15)
    board.send(b'5')
    text += board.wait('[rr] ready', 30)
    text += board.read(0.5)
    board.pad(16)                    # hold fire
    arm('A_bitmap', False)
    arm('B_bytewalk', True)
    arm('A2_bitmap', True)
    board.exit('rrootage')
finally:
    board.close()

out.with_suffix('.txt').write_text(text, encoding='utf-8', errors='replace')


def kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}


def arm_lines(block):
    """RRBN + the worst-frame RRBX/RRBY for one arm."""
    res = {}
    m = re.search(r'RRBN ([^\r\n]+)', block)
    if not m:
        return res
    res['rrbn'] = kv(m.group(1))
    hm = re.search(r'hash=([0-9a-fA-F]{16})', m.group(1))
    if hm:
        res['hash'] = hm.group(1)
    res['rrbx'] = [kv(x) for x in re.findall(r'RRBX ([^\r\n]+)', block)]
    res['rrby'] = [kv(x) for x in re.findall(r'RRBY ([^\r\n]+)', block)]
    res['rrbz'] = [kv(x) for x in re.findall(r'RRBZ ([^\r\n]+)', block)]
    res['alloc'] = re.findall(r'foe_alloc_bm=(\d)', block)
    return res


blocks = re.split(r'(?=\[rr\] BENCH start)', text)
arms = []
for b in blocks:
    a = arm_lines(b)
    if a.get('rrbn'):
        arms.append(a)

names = ['A_bitmap', 'B_bytewalk', 'A2_bitmap']
for i, a in enumerate(arms):
    n = a['rrbn']
    print('--- %s (foe_alloc_bm=%s) hash=%s' % (
        names[i] if i < len(names) else 'extra',
        (a['alloc'] or ['?'])[-1], a.get('hash')))
    for k in ('foe_w3_us', 'foe_mx_us', 'foe_p50_us', 'bml_us', 'mv_us',
              'bml_w3_us', 'bml_mx_us', 'nf_w3', 'steps', 'impl', 'used', 'lives'):
        print('    %-12s %s' % (k, n.get(k)))
    if a['rrbz']:
        print('    RRBZ %s' % a['rrbz'][-1])
    for x in a['rrbx'][:3]:
        print('    RRBX %s' % x)
    for x in a['rrby'][:3]:
        print('    RRBY %s' % x)

if len(arms) != 3:
    raise SystemExit('expected 3 arms, got %d' % len(arms))
hashes = {a.get('hash') for a in arms}
print('\nhash set across arms: %s  (same-boot load-shape check)' % hashes)
print('bitmap_bad across arms: %s  (must all be 0)' % [a['rrbz'][-1].get('bitmap_bad') for a in arms if a['rrbz']])
