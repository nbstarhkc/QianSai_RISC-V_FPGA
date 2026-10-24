"""Real compact phase0/32 template RTL chain; software approximation oracle.

No production/board changes. Default runs ONE 16-sprite real fixture and small
negative controls. --subset 1000 is an explicit subsequent full-frame run.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile

import numpy as np
from perf_destination_workset import ROOT, assets, capture, sha
from perf_destination_chain_probe import initialize
from perf_tile_chain_probe import compile_tb
from perf_batch_probe import execute, read_pixels, GUARD_WORDS
from perf_prerotated_templates import (geometry, sample, active_map, bake,
                                       translated, composite, background, edge,
                                       visual_metrics)

MODULES = ['perf_template_command_stream.v', 'perf_span_stream.v',
           'perf_tuple_rom_decoder.v', 'perf_span_blitter_w2.v',
           'pixel_pair.v', 'axi_bridge_w2.v']


def records_for(work, size):
    raw = (work / 'records.bin').read_bytes()
    pos = 0
    while pos < len(raw):
        sz, live, tick, nr = struct.unpack_from('<4I', raw, pos)
        pos += 16
        rec = np.frombuffer(raw, '<u4', nr * 4, pos).reshape(-1, 4).copy()
        pos += nr * 16
        if (sz, live, tick) == (size, 1000, 600):
            return rec
    raise AssertionError('real fixture not captured')


def trig():
    cs, sn = [np.array([int(s, 16) for s in (ROOT / 'stream/rtl' / name).read_text().split()],
                       dtype=np.uint32).view(np.int32) for name in ('d2_cos.hex', 'd2_sin.hex')]
    return np.concatenate((cs, -sn, -cs, sn)), np.concatenate((sn, cs, -sn, -cs))


def alpha_composite(fb, points):
    for (x, y), src in points.items():
        a = src >> 24
        if not a:
            continue
        dst = int(fb[y, x])
        rgb = [((((src >> s) & 255) * a + ((dst >> s) & 255) * (255-a) + 127) // 255)
               for s in (16, 8, 0)]
        fb[y, x] = 0xff000000 | rgb[0] << 16 | rgb[1] << 8 | rgb[2]


def stats(out, prefix):
    return {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', '\n'.join(
        line for line in out.splitlines() if line.startswith(prefix)))}


def compare(pixels, expected, initial):
    assert len(pixels) == len(initial), 'incomplete full-frame dump'
    assert pixels[:GUARD_WORDS] == initial[:GUARD_WORDS], 'leading guard corruption'
    assert pixels[-GUARD_WORDS:] == initial[-GUARD_WORDS:], 'trailing guard corruption'
    actual = np.array(pixels[GUARD_WORDS:-GUARD_WORDS], dtype=np.uint32).reshape(360, 640)
    return int(np.count_nonzero(actual != expected))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--size', type=int, choices=(14, 16), default=16)
    ap.add_argument('--subset', type=int, choices=(16, 1000), default=16)
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--pipeline1', type=int, choices=(0, 1), nargs='?', const=1, default=0,
                    help='Pass PIPELINE to real blitter; default preserves serial baseline')
    ap.add_argument('--prefetch1', type=int, choices=(0, 1), nargs='?', const=1, default=0,
                    help='Parser next-run lookahead; tuple-priority shared ROM with accepted-owner response tag')
    ap.add_argument('--modules-stable', action='store_true', help='Coordinator confirmed parser and blitter unit regressions stable; required to simulate')
    ap.add_argument('--compile-only', action='store_true')
    ap.add_argument('--skip-negative', action='store_true')
    ap.add_argument('--direct-full', action='store_true', help='Also run ONE original real 1000-op4 reference, not repeated for negatives')
    ap.add_argument('--sim-timeout', type=int, default=3600)
    ap.add_argument('--zig', default=str(Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'))
    ap.add_argument('--iverilog', default=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe')
    ap.add_argument('--vvp', default=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe')
    ap.add_argument('--report', type=Path, default=ROOT / 'logs/perf_template_chain.json')
    args = ap.parse_args()
    if not args.compile_only and not args.modules_stable:
        ap.error('modules are in flight: use --compile-only until coordinator confirms stable; no fake execution')
    if args.seed == 0:
        ap.error('seed must be nonzero')
    stem = ROOT / f'logs/perf_prerotated_templates/shape0_size{args.size}_a32'
    meta = json.loads(stem.with_name(stem.name + '_format.json').read_text())
    raw = stem.with_suffix('.bin').read_bytes()
    assert bytes(int(x, 16) for x in stem.with_suffix('.mem').read_text().split()) == raw
    assert len(raw) == meta['total_bytes'] and meta['phase'] == [0, 0]
    report = dict(status='FAIL', configuration={k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()},
                  runs={}, compact_rom_bytes=len(raw), palette_bytes=meta['palette_entries']*16,
                  golden='software same phase0 nearest32 template, NOT original exact rotation',
                  approximation='phase0 loses actual mapping phase; 32-angle quantization is deliberate',
                  cycle_scope='first sprite valid to final physical B handshake inclusive; ROM descriptor/header/tuple and span launch included; palette/bank load excluded',
                  ddr_policy='same independent read/write LFSR128 slave for template/direct, same 3+rng[7:5] B delay; direct keeps transaction-lock arbitration overhead',
                  limitations=['RTL only, no board/FPS claim', 'Fixed Boss endpoint, pat1 live1000 tick600; excludes CPU/frontend and HUD/background',
                               'Current MAX only for performance; independent small alpha order controls'])
    report['provenance'] = {str(p.relative_to(ROOT)): sha(p) for p in
        [ROOT / 'stream/rtl' / m for m in MODULES] + [stem.with_suffix('.bin'), stem.with_suffix('.mem'),
        ROOT / 'stream/tb/tb_perf_template_chain.sv', Path(__file__)]}
    try:
        with tempfile.TemporaryDirectory(prefix='perf_template_chain_') as temp:
            work = Path(temp)
            source = (ROOT / 'stream/tb/tb_perf_template_chain.sv').read_text().replace(
                'ROM_BYTES=6824, PALETTE_OFFSET=6360, TUPLES=29',
                f"ROM_BYTES={len(raw)}, PALETTE_OFFSET={meta['palette_offset']}, TUPLES={meta['palette_entries']}")
            source = source.replace('parameter integer PIPELINE=0;',
                                    f'parameter integer PIPELINE={args.pipeline1};')
            source = source.replace('parameter integer PREFETCH=0;',
                                    f'parameter integer PREFETCH={args.prefetch1};')
            image = compile_tb(args.iverilog, work, source, 'tb_perf_template_chain', MODULES)
            if args.compile_only:
                report['status'] = 'COMPILE_ONLY_NOT_EXECUTED'
                return
            cells, atlas = assets()
            captured = capture(work, cells, args.zig, args.iverilog, args.vvp, 1)
            case = next(c for c in captured if c['size'] == args.size and c['live'] == 1000 and c['tick'] == 600)
            recs = records_for(work, args.size)
            images = [np.frombuffer(atlas, '<u4', c['w']*c['h'], c['off']).reshape(c['h'], c['w']) for c in cells]
            cs, sn = trig()
            bank = bake(args.size, 32, (0, 0), recs[0], cells, images, cs, sn)
            # Validate resources against independent existing baker, not merely a
            # second decoder of the same emitted run bytes.
            palette = np.frombuffer(raw, '<u4', offset=meta['palette_offset']).reshape(-1, 4)
            for a, t in enumerate(bank):
                off, nb, nr, dx, dy, reserved = struct.unpack_from('<IIHhhH', raw, a*16)
                p = 512 + off
                assert (dx, dy, nr, reserved) == (t['dx'], t['dy'], len(t['runs']), 0)
                for yy, xx, ids in t['runs']:
                    y, x, n = struct.unpack_from('<BBH', raw, p); p += 4
                    assert (y, x, n) == (yy, xx, len(ids))
                    tuples = np.frombuffer(raw, np.uint8, n, p); p += n
                    for color in range(4):
                        assert np.array_equal(palette[tuples, color], images[color].ravel()[ids])
                assert p == 512 + off + nb
            points = []
            commands = []
            exact = background()
            bbox = 0
            for i, rec in enumerate(recs):
                color = int(rec[3]) >> 10 & 3
                g = geometry(rec, cells[color], cs, sn)
                d = case['descriptors'][i]
                assert list(map(int, d[2:5])) == [0x100000+g['y']*2560+g['x']*4, g['w'], g['h']]
                assert list(map(int, d.view(np.int32)[12:18])) == [g[k] for k in ('u','v','du','dv','ru','rv')]
                a = ((int(rec[3]) & 1023) + 16) >> 5 & 31
                commands.append([80+edge(g['sx']), edge(g['sy']), a, color])
                points.append(translated(bank[a], g['sx'], g['sy'], images[color]))
                if i < args.subset:
                    p, _ = sample(g, images[color]); composite(exact, active_map(g, p))
                    bbox += g['w']*g['h']
            init = work / 'init.hex'; initial = initialize(init, atlas)
            def run(label, cmds, pts, operation=0, negative=0, expect_reject=False):
                cp = work / 'sprites.hex'; dump = work / 'pixels.hex'
                cp.write_text('\n'.join(f'{int(v)&0xffffffff:08x}' for cmd in cmds for v in cmd))
                golden = background()
                for pp in pts:
                    (alpha_composite if operation else composite)(golden, pp)
                command = [args.vvp, str(image), f'+INIT={init.as_posix()}', f'+SPRITES={cp.as_posix()}',
                           f'+ROM={stem.with_suffix(".mem").as_posix()}', f'+DUMP={dump.as_posix()}',
                           f'+ITEMS={len(cmds)}', f'+SEED={args.seed}', f'+NEGATIVE={negative}', f'+ALPHA={operation}']
                result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True, timeout=args.sim_timeout)
                out = result.stdout + result.stderr
                if expect_reject and result.returncode:
                    assert 'FATAL:' in out and ('parser error' in out or 'fault' in out), out
                    report['runs'][label] = dict(expected_rejection=True, stdout=out)
                    return
                assert result.returncode == 0 and 'PERF_TEMPLATE_CHAIN SIM_DONE' in out, out
                px = read_pixels(dump); diff = compare(px, golden, initial)
                st = stats(out, 'TEMPLATE '); st.update(mismatches=diff, guards_unchanged=True, stdout=out)
                st['total_read_bus_bytes'] = st['bg_bytes'] + st['texture_bytes']
                st['total_ddr_bus_bytes'] = st['total_read_bus_bytes'] + st['write_bus_bytes']
                report['runs'][label] = st
                assert (diff > 0 if expect_reject else diff == 0), (label, diff)
                assert st['aw'] == st['b'] and st['logical_inputs'] == st['sprites'] == len(cmds)
                if not expect_reject:
                    assert st['effective_pixels'] == sum(map(len, pts))
                    assert st['texture_bytes'] == 0
                print('TEMPLATE RUN', label, {k:v for k,v in st.items() if k != 'stdout'}, flush=True)
                return golden
            n = args.subset
            golden = run('current_max', commands[:n], points[:n])
            report['source_stencil'] = dict(original_bbox_samples=bbox, effective_pixels=sum(map(len, points[:n])),
                transparent_bbox_not_read=True, external_source_read_bytes=report['runs']['current_max']['texture_bytes'])
            report['visual_against_original_exact_only'] = visual_metrics(exact, golden)
            report['original_record_sha256'] = hashlib.sha256(recs[:n].tobytes()).hexdigest()
            if not args.skip_negative:
                run('wrong_header_negative', commands[:1], points[:1], negative=2, expect_reject=True)
                run('wrong_source_offset_negative', commands[:16], points[:16], negative=3, expect_reject=True)
                # Two different real colors at the SAME real sprite position:
                # order-sensitive alpha fixture, not current MAX performance.
                cmd0 = commands[0].copy(); cmd1 = cmd0.copy(); cmd1[3] = (cmd0[3]+1) % 4
                g = geometry(recs[0], cells[0], cs, sn)
                pp = [translated(bank[cmd0[2]], g['sx'], g['sy'], images[c[3]]) for c in (cmd0, cmd1)]
                run('ordered_alpha', [cmd0, cmd1], pp, operation=1)
                run('reversed_alpha_negative', [cmd0, cmd1], pp, operation=1, negative=1, expect_reject=True)
            if args.direct_full:
                direct_source = (ROOT/'stream/tb/tb_perf_destination_chain.sv').read_text()
                direct_source = direct_source.replace('!read_active&&!rvalid&&!write_active&&!bpending&&!bvalid&&rng[0]', '!read_active&&!rvalid&&rng[0]').replace(
                    '!read_active&&!rvalid&&!write_active&&!bpending&&!bvalid&&!s_arvalid&&rng[1]', '!write_active&&!bpending&&!bvalid&&rng[1]')
                direct_image = compile_tb(args.iverilog, work, direct_source, 'tb_perf_destination_chain',
                    ['perf_destination_cache_w2.v', 'blit_dma_w2.v', 'axi_bridge_w2.v'])
                desc = work/'direct.hex'; dump = work/'direct_pixels.hex'
                desc.write_text('\n'.join(f'{int(v):08x}' for v in case['descriptors'].ravel()))
                out = execute([args.vvp, str(direct_image), f'+INIT={init.as_posix()}', f'+DESC={desc.as_posix()}',
                    f'+DUMP={dump.as_posix()}', '+ITEMS=1000', '+DIRECT=1', f'+SEED={args.seed}'], timeout=args.sim_timeout)
                assert 'PERF_DESTINATION_CHAIN SIM_DONE' in out
                direct_exact = background()
                for rec in recs:
                    c = int(rec[3]) >> 10 & 3; g = geometry(rec, cells[c], cs, sn)
                    p, _ = sample(g, images[c]); composite(direct_exact, active_map(g, p))
                diff = compare(read_pixels(dump), direct_exact, initial)
                assert diff == 0, ('direct software exact mismatch', diff)
                st = stats(out, 'CHAIN '); st.update(mismatches=diff, stdout=out)
                st['total_ddr_bus_bytes'] = st['bg_bytes']+st['texture_bytes']+st['write_bus_bytes']
                report['runs']['direct_original_1000'] = st
                if n == 1000:
                    report['template_over_direct_cycles'] = report['runs']['current_max']['full_cycles']/st['full_cycles']
            report['status'] = 'PASS_APPROXIMATE_TEMPLATE_CHAIN'
    except Exception as exc:
        report['error'] = str(exc)
        raise
    finally:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
        print(report['status'], args.report, flush=True)


if __name__ == '__main__':
    main()
