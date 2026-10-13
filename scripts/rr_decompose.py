"""Decompose rRootage per-section frame time into geometry / mapping /
descriptor / engine-wait, using only instruments that already exist in the
firmware. No new firmware code, no Flash write.

The four points come from the existing cost ladder (see rr_board.h):
  'n' toggles rr_diag_nopush -> rr_submit_affine returns before the 640x480
      mapping, so only the drawBullets loop, get_deg and d2_shape geometry run.
  'j' cycles rr_diag_stage 0 -> 1 -> 2 -> 0:
      1 = geometry + mapping, nothing submitted
      2 = + 20-word descriptor stores into a scratch ring (no engine, no APB
          doorbell, no whole-cache publish)
      0 = the real path (engine + doorbell + publish)
Each step's difference is one layer of cost, and the firmware's RRS line
already reports, per section, how much of that section was spent blocked on
the command ring.

usage:
  rr_decompose.py [--port COM11|auto] [--seconds 6] [--bench] [--out logs/rr_decompose]

Prerequisites (run separately, both documented in HANDOFF.md):
  python scripts/load_ddr_robust.py     # chunked DDR load + readback verify
  python scripts/dev.py --no-build      # boot the loaded image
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

SECTIONS = ('bg', 'boss', 'laser', 'frag', 'ship', 'bullet', 'hud', 'drain',
            'menu', 'player', 'bossup', 'foe', 'fragup', 'present', 'engine',
            'ringwait')


def parse_kv(line):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', line)}


def parse_windows(text):
    """One entry per RR telemetry window."""
    rows = []
    for block in re.split(r'(?=RR frame=)', text):
        if not block.startswith('RR frame='):
            continue
        head = parse_kv(block.splitlines()[0])
        row = {'status': head.get('status'), 'stage': head.get('stage'),
               'bullets': head.get('bullets')}
        fps = re.search(r'rr_fps=([0-9a-fA-F]{8})', block)
        if fps:
            row['fps'] = int(fps.group(1), 16)
        for label, key in (('RRP us/frame', 'mean'), ('RRS us/frame', 'stall'),
                           ('RRPX us/worst', 'worst')):
            m = re.search(re.escape(label) + r' ([^\r\n]+)', block)
            if m:
                row[key] = parse_kv(m.group(1))
        m = re.search(r'RRD cmds=(\d+) bbox=(\d+)', block)
        if m:
            row['cmds'] = int(m.group(1))
            row['bbox'] = int(m.group(2))
        rows.append(row)
    return rows


def combat_rows(text):
    return [r for r in parse_windows(text) if r.get('status') == 1 and 'worst' in r]


def median(values):
    if not values:
        return None
    s = sorted(values)
    return s[len(s) // 2]


def summarize(text, skip_first=True):
    """Median over complete telemetry windows.

    rr_telemetry reports every 60 frames, so at 60-110 ms/frame ONE window spans
    4-6 s. A window that straddles a mode change mixes both arms, so the first
    window after a key press is dropped.
    """
    rows = combat_rows(text)
    if skip_first:
        rows = rows[1:]
    if not rows:
        return None
    out = {'windows': len(rows),
           'bullets': median([r.get('bullets', 0) for r in rows]),
           'cmds': median([r.get('cmds', 0) for r in rows]),
           'fps': median([r.get('fps', 0) for r in rows])}
    for src, key in (('worst', 'worst_us'), ('mean', 'mean_us'), ('stall', 'stall_us')):
        out[key] = {name: median([r[src].get(name, 0) for r in rows if src in r])
                    for name in SECTIONS}
    # RRPX reports its own wall-clock total, which is authoritative (it includes
    # the un-bucketed 'other' slice that the per-section sum cannot see).
    out['worst_total_us'] = median([r['worst'].get('total', 0) for r in rows if 'worst' in r])
    out['per_window'] = [{'bullets': r.get('bullets'), 'cmds': r.get('cmds'),
                          'fps': r.get('fps'),
                          'total': r.get('worst', {}).get('total'),
                          'drain': r.get('worst', {}).get('drain'),
                          'bullet': r.get('worst', {}).get('bullet'),
                          'foe': r.get('worst', {}).get('foe'),
                          'engine': r.get('worst', {}).get('engine')}
                         for r in rows]
    return out


def detect_port():
    import serial.tools.list_ports
    candidates = []
    for info in serial.tools.list_ports.comports():
        if info.vid == 0x0403:
            candidates.append(info.device)
    for port in candidates:
        try:
            ser = __import__('serial').Serial(port, 230400, timeout=0.3)
        except Exception:
            continue
        try:
            text = ''
            end = time.monotonic() + 3.0
            while time.monotonic() < end:
                text += ser.read(4096).decode('ascii', errors='replace')
        except Exception:
            ser.close()
            continue
        ser.close()
        if 'GC hub' in text or 'RR frame=' in text or '[rr]' in text:
            return port
    return None


def run_phase(board, seconds, restart):
    """Restart the fixed bench (same seed/positions) so every arm sees the same
    workload, then measure. The restart banner is consumed here, and summarize()
    drops the straddling first window."""
    if restart:
        banner = board.tap('y')
        if 'BENCH start' not in banner:
            board.wait('BENCH start', 5)
        board.pad(16)
    return summarize(board.read(seconds))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', default='COM11', help="'auto' scans FTDI VCPs")
    ap.add_argument('--seconds', type=float, default=14.0, help='per phase')
    ap.add_argument('--bench', action='store_true',
                    help="start the fixed 'y' barrage bench first")
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/rr_decompose')
    args = ap.parse_args()

    port = detect_port() if args.port == 'auto' else args.port
    if not port:
        print('no board UART found; check USB re-plug / COM port number')
        return 2
    print('using port', port)

    args.out.parent.mkdir(parents=True, exist_ok=True)
    board = Board(port, args.out.with_suffix('.uart.log'))
    result = {'port': port, 'bench': args.bench}
    try:
        board.pad(0)
        board.send(b'q')
        board.read(1)
        board.wait('GC hub', 15)
        board.send(b'5')
        ready = board.wait('[rr] ready', 30)
        m = re.search(r'triple_buffer=([0-9a-fA-F]+)', ready)
        result['triple_buffer'] = int(m.group(1), 16) if m else None

        if args.bench:
            banner = board.tap('y')
            if 'BENCH start' not in banner:
                board.wait('BENCH start', 5)
            board.pad(16)
            board.read(1.5)

        # Fresh boot: nopush=0, stage=0. Each phase restarts the fixed bench so
        # both arms sample the identical workload.
        board.tap('n')                      # nopush=1
        result['geometry_only'] = run_phase(board, args.seconds, args.bench)
        board.tap('n')                      # nopush=0
        board.tap('j')                      # stage=1
        result['with_mapping'] = run_phase(board, args.seconds, args.bench)
        board.tap('j')                      # stage=2
        result['with_descriptor'] = run_phase(board, args.seconds, args.bench)
        board.tap('j')                      # stage=0
        result['real'] = run_phase(board, args.seconds, args.bench)
        result['tail'] = board.read(1.0)
        board.exit('rrootage')
    finally:
        board.close()

    m = re.search(r'sched_frames=([0-9a-fA-F]+) sched_stalls=([0-9a-fA-F]+) '
                  r'sched_pub=([0-9a-fA-F]+) sched_wait=([0-9a-fA-F]+)', result['tail'])
    if m:
        result['sched'] = {'frames': int(m.group(1), 16), 'stalls': int(m.group(2), 16),
                           'publish_us': int(m.group(3), 16), 'wait_us': int(m.group(4), 16)}

    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n',
                                             encoding='utf-8')

    phases = [k for k in ('geometry_only', 'with_mapping', 'with_descriptor', 'real')
              if result.get(k)]
    if not phases:
        print('no combat telemetry captured; is the game in status=1?')
        return 1

    print('\n%-16s %3s %7s %8s %7s %7s %7s %7s %7s %7s %7s' %
          ('phase', 'win', 'bullets', 'total', 'bullet', 'foe', 'boss', 'frag',
           'hud', 'engine', 'ringwait'))
    for name in phases:
        w = result[name]['worst_us']
        print('%-16s %3d %7s %8s %7s %7s %7s %7s %7s %7s %7s' %
              (name, result[name]['windows'], result[name]['bullets'],
               result[name]['worst_total_us'],
               w['bullet'], w['foe'], w['boss'], w['frag'], w['hud'], w['engine'], w['ringwait']))

    print('\n%-16s %10s %10s %10s %10s' % ('ring-stall', 'bullet', 'foe', 'boss', 'frag'))
    for name in phases:
        s = result[name]['stall_us']
        print('%-16s %10s %10s %10s %10s' % (name, s['bullet'], s['foe'], s['boss'], s['frag']))

    print('\nper-window spread (worst-frame us):')
    for name in phases:
        print(' ', name)
        for i, w in enumerate(result[name]['per_window']):
            print('    win%d bullets=%-5s cmds=%-5s fps=%-3s total=%-7s bullet=%-7s foe=%-7s engine=%s'
                  % (i, w['bullets'], w['cmds'], w['fps'], w['total'], w['bullet'],
                     w['foe'], w['engine']))

    if 'real' in result and 'geometry_only' in result:
        print('\nbullet section decomposition (worst-frame us):')
        g = result['geometry_only']['worst_us']['bullet']
        mp = result['with_mapping']['worst_us']['bullet'] - g
        ds = result['with_descriptor']['worst_us']['bullet'] - result['with_mapping']['worst_us']['bullet']
        en = result['real']['worst_us']['bullet'] - result['with_descriptor']['worst_us']['bullet']
        print('  geometry only (loop+get_deg+d2_shape) : %8d' % g)
        print('  + 640x480 -> 480x360 mapping           : %8d' % mp)
        print('  + 20-word descriptor stores            : %8d' % ds)
        print('  + engine / doorbell / cache publish    : %8d' % en)
        print('  (RRS bullet stall, measured directly)  : %8d'
              % result['real']['stall_us']['bullet'])
    if 'triple_buffer' in result:
        print('\ntriple_buffer =', result['triple_buffer'])
    if 'sched' in result:
        print('sched =', result['sched'])
    print('\njson:', args.out.with_suffix('.json'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
