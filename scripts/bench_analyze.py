#!/usr/bin/env python3
"""Turn the benchmark's UART output into numbers.

The firmware prints one `BM <name> px=.. n=.. t_min=.. t_med=.. t_max=.. eng=..
flush=.. fl=..` line per point (hex values, CLINT ticks at 10 ns each).

Reports:
  - per-point throughput in Mpx/s and ns per descriptor
  - the marginal cost per pixel and the fixed cost per descriptor, fitted from
    the area and descriptor-count sweeps
  - a CPU vs engine table at matched pixel counts

Usage: python scripts/bench_analyze.py <uart.log> [--json out.json]
"""
import argparse
import json
import re
import sys
from pathlib import Path

TICK_NS = 10.0          # CLINT tick at 100 MHz
PX_PER_FRAME = 640 * 360

LINE = re.compile(r'^BM (\S+)(.*)$')


def parse(text):
    points = []
    for raw in text.replace('\r', '\n').split('\n'):
        m = LINE.match(raw.strip())
        if not m:
            continue
        name, rest = m.group(1), m.group(2)
        kv = dict(re.findall(r'(\w+)=([0-9a-fA-F]+)', rest))
        # A point needs a pixel count and a median time; anything else is a
        # header or a truncated line and must not abort the whole report.
        if 'px' not in kv or 't_med' not in kv:
            continue
        p = {'name': name}
        for k, v in kv.items():
            p[k] = int(v, 16)
        points.append(p)
    return points


def mpx_per_s(p):
    """Median time in ticks -> millions of pixels per second."""
    if not p.get('t_med'):
        return 0.0
    ns = p['t_med'] * TICK_NS
    return p['px'] / ns * 1000.0 if ns else 0.0


def classify(p):
    if p['name'].startswith('tex'):
        return 'hw'      # the texture-residency sweep is engine-only
    fl = p.get('fl', 0)
    if fl & 2:
        return 'cpu_sync' if fl & 4 else 'cpu'
    if fl & 1:
        return 'hw'
    return 'other'


def fit_line(xs, ys):
    """Least squares y = a + b*x. Returns (a, b)."""
    n = len(xs)
    if n < 2:
        return (ys[0] if ys else 0.0, 0.0)
    sx = sum(xs); sy = sum(ys)
    sxx = sum(x * x for x in xs); sxy = sum(x * y for x, y in zip(xs, ys))
    den = n * sxx - sx * sx
    if den == 0:
        return (sy / n, 0.0)
    b = (n * sxy - sx * sy) / den
    a = (sy - b * sx) / n
    return (a, b)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('log', type=Path)
    ap.add_argument('--json', type=Path)
    args = ap.parse_args()

    text = args.log.read_text(encoding='utf-8', errors='replace')
    pts = parse(text)
    if not pts:
        raise SystemExit('no BM lines in ' + str(args.log))

    groups = {}
    for p in pts:
        groups.setdefault((p['name'], classify(p)), []).append(p)

    print(f'{len(pts)} points from {args.log}')
    print()
    print(f'{"point":<18} {"kind":<9} {"px":>8} {"n":>5} '
          f'{"min_ns":>10} {"Mpx/s":>8} {"ns/cmd":>9}')
    print('-' * 72)
    rows = []
    for (name, kind), group in sorted(groups.items()):
        for p in group:
            # t_min is the clean sample: every point is preceded by a fence that
            # can absorb the previous point's tail, and exactly one of the nine
            # samples carries that residue. Median would smear it across all
            # points; min isolates the steady-state cost.
            ns = p.get('t_min', p['t_med']) * TICK_NS
            ns_cmd = ns / p['n'] if p.get('n') else 0.0
            row = {
                'point': name, 'kind': kind, 'px': p['px'], 'cmds': p.get('n', 0),
                'ns_med': round(ns, 1), 'mpx_s': round(mpx_per_s(p), 2),
                'ns_per_cmd': round(ns_cmd, 1),
                'flush_ns': round(p.get('flush', 0) * TICK_NS, 1),
                'ring_stall': bool(p.get('fl', 0) & 8),
            }
            rows.append(row)
            print(f'{name:<18} {kind:<9} {p["px"]:>8} {p.get("n",0):>5} '
                  f'{ns:>10.0f} {mpx_per_s(p):>8.2f} {ns_cmd:>9.1f}')

    # --- marginal cost per pixel, from the single-descriptor area sweeps ---
    print()
    print('Area sweep fit (single descriptor): t = fixed + marginal * px')
    print(f'{"op":<8} {"kind":<9} {"fixed_ns":>10} {"ns/px":>10} {"px/cycle":>10}')
    print('-' * 52)
    fits = {}
    for op in ('s_fill', 's_copy', 's_blend'):
        for kind in ('hw', 'cpu', 'cpu_sync'):
            sel = [p for p in pts if p['name'] == op and classify(p) == kind]
            if len(sel) < 2:
                continue
            xs = [p['px'] for p in sel]
            ys = [p.get('t_min', p['t_med']) * TICK_NS for p in sel]
            a, b = fit_line(xs, ys)
            fits[f'{op}:{kind}'] = {'fixed_ns': round(a, 1), 'ns_per_px': round(b, 3)}
            pxc = 10.0 / b if b > 0 else 0.0   # ns/px -> px per 10 ns cycle
            print(f'{op[2:]:<8} {kind:<9} {a:>10.0f} {b:>10.3f} {pxc:>10.3f}')

    # --- per-descriptor fixed cost, from the count sweep ---
    print()
    print('Descriptor sweep (240x240 fixed): t = fixed_per_cmd * n + engine_base')
    sel = [p for p in pts if p['name'] == 'd_fill']
    if len(sel) >= 2:
        xs = [p['n'] for p in sel]
        ys = [p.get('t_min', p['t_med']) * TICK_NS for p in sel]
        a, b = fit_line(xs, ys)
        fits['d_fill'] = {'fixed_per_cmd_ns': round(b, 1), 'base_ns': round(a, 1)}
        print(f'  {b:.0f} ns per descriptor, {a:.0f} ns base')

    # --- speedup table at matched pixel counts ---
    print()
    print('CPU (with write-back) vs engine at matched pixel counts')
    print(f'{"px":>8} {"op":<6} {"cpu_ns":>10} {"hw_ns":>10} {"speedup":>8}')
    print('-' * 46)
    speed = []
    for op in ('s_fill', 's_copy', 's_blend'):
        by_px = {}
        for p in pts:
            if p['name'] != op:
                continue
            kind = classify(p)
            if kind in ('cpu_sync', 'hw'):
                by_px.setdefault(p['px'], {})[kind] = p.get('t_min', p['t_med']) * TICK_NS
        for px, d in sorted(by_px.items()):
            if 'cpu_sync' in d and 'hw' in d and d['hw'] > 0:
                sp = d['cpu_sync'] / d['hw']
                speed.append({'op': op[2:], 'px': px,
                              'cpu_ns': round(d['cpu_sync']), 'hw_ns': round(d['hw']),
                              'speedup': round(sp, 2)})
                print(f'{px:>8} {op[2:]:<6} {d["cpu_sync"]:>10.0f} {d["hw"]:>10.0f} {sp:>8.2f}x')

    if args.json:
        args.json.write_text(json.dumps({'points': rows, 'fits': fits,
                                         'speedup': speed}, indent=2) + '\n',
                             encoding='utf-8')
        print(f'\nwrote {args.json}')


if __name__ == '__main__':
    main()
