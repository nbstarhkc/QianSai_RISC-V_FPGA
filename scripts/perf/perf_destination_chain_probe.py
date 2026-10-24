"""Original-order real PERF -> sprite_batch -> blit_dma_w2 destination-cache probe.
Only this private TB/probe and logs are outputs; compilation/capture stays in OS temp.
"""
import argparse
from collections import OrderedDict
import hashlib
import json
from pathlib import Path
import re
import shutil
import tempfile

import numpy as np
from perf_destination_workset import ROOT, assets, capture, sha
from perf_tile_chain_probe import compile_tb
from perf_batch_probe import execute, read_pixels, GUARD_WORDS

NW = 700000
BASE = 0x0ff000
FRAME_WORDS = 640 * 360


def initialize(path, atlas):
    """Real atlas and spatially varying opaque framebuffer; guards cover both ends."""
    mem = np.full(NW, 0xFF102030, dtype=np.uint32)
    y, x = np.indices((360, 640), dtype=np.uint32)
    fb = 0xFF000000 | ((x * 3 + y) % 97 << 16) | ((x + y * 5) % 89 << 8) | ((x * 7 + y * 3) % 83)
    mem[GUARD_WORDS:GUARD_WORDS + FRAME_WORDS] = fb.ravel()
    start = (0x300000 - BASE) // 4
    mem[start:start + len(atlas) // 4] = np.frombuffer(atlas, '<u4')
    path.write_text('\n'.join(f'{int(w):08x}' for w in mem))
    return mem[:FRAME_WORDS + 2 * GUARD_WORDS].tolist()


def sector_fifo_model(descriptors, cells, atlas, slots=8):
    """Offline FIFO sector-valid model with actual row reads and nonzero writes.

    No RTL destination execution. Source UV/alpha is exact; row read then row
    write serializes the core's overlapping row buffers, so replacement timing
    is an estimate, not an exact bus replay or a cycle prediction.
    """
    textures = {0x300000 + c['off']: np.frombuffer(atlas, '<u4', c['w'] * c['h'], c['off']).reshape(c['h'], c['w']) for c in cells}
    cache = OrderedDict()
    reads = allocations = evictions = writeback = direct_read = direct_write = 0
    def access(pixel, dirty=False):
        nonlocal reads, allocations, evictions, writeback
        y, x = divmod(pixel, 640)
        tag, sector = (y // 16) * 40 + x // 16, (y % 16) * 4 + (x % 16) // 4
        if tag not in cache:
            allocations += 1
            if len(cache) == slots:
                _, (_, olddirty) = cache.popitem(last=False)
                evictions += 1
                writeback += len(olddirty) * 16
            cache[tag] = (set(), set())
        valid, changed = cache[tag]
        if sector not in valid:
            valid.add(sector)
            reads += 16
        if dirty:
            changed.add(sector)
    for d in descriptors:
        assert int(d[19]) == 0x86000000, 'current MAX only'
        signed = d.view(np.int32)
        u, v, du, dv, ru, rv = map(int, signed[12:18])
        w, h = int(d[3]), int(d[4])
        x0 = ((int(d[2]) - 0x100000) % 2560) // 4
        y0 = (int(d[2]) - 0x100000) // 2560
        tw, th = int(d[11]) & 65535, int(d[11]) >> 16
        for y in range(h):
            xs = np.arange(w, dtype=np.int64)
            us, vs = (u + y * ru + xs * du) >> 16, (v + y * rv + xs * dv) >> 16
            inside = (us >= 0) & (us < tw) & (vs >= 0) & (vs < th)
            live = np.zeros(w, dtype=bool)
            live[inside] = (textures[int(d[1])][vs[inside], us[inside]] >> 24) != 0
            # Respect page boundaries, as blit_dma_w2 does when allocating rows.
            pos = 0
            while pos < w:
                address = int(d[2]) + y * 2560 + pos * 4
                count = min(w - pos, (4096 - address % 4096) // 4)
                active = np.nonzero(live[pos:pos + count])[0]
                if len(active):
                    span = ((address % 16 + count * 4 + 15) // 16) * 16
                    direct_read += span
                    direct_write += span
                    # MAX requires background for every nonempty chunk; the
                    # core requests the whole chunk, not only live texels.
                    for x in range(pos, pos + count):
                        access((y0 + y) * 640 + x0 + x)
                    for x in active:
                        access((y0 + y) * 640 + x0 + pos + int(x), True)
                pos += count
    final_flush = sum(len(dirty) * 16 for _, dirty in cache.values())
    writeback += final_flush
    return dict(status='OFFLINE_MODEL_NOT_RTL', descriptors=len(descriptors), slots=slots,
                sector_read_bytes=reads, dirty_write_bytes=writeback,
                total_destination_bytes=reads + writeback, tile_allocations=allocations,
                dirty_evictions=evictions, final_flush_bytes=final_flush,
                direct_read_bytes=direct_read, direct_write_bus_bytes=direct_write,
                direct_total_destination_bytes=direct_read + direct_write,
                saved_destination_bytes=direct_read + direct_write - reads - writeback,
                destination_ratio=(reads + writeback) / (direct_read + direct_write),
                ordering_limit='row read then write; core overlapping buffers can alter FIFO timing')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--size', type=int, choices=(14, 16), default=16)
    ap.add_argument('--live', type=int, choices=(700, 1000, 1200), default=1000)
    ap.add_argument('--subset', type=int, choices=(64, 256, 700, 1000, 1200), default=64)
    ap.add_argument('--slots', type=int, choices=(4, 8), default=8)
    ap.add_argument('--max-only', action='store_true', help='Run current MAX direct/cache only; retain full pixels/guards/fence checks')
    ap.add_argument('--sim-timeout', type=int, default=3600, help='Wall-clock seconds per RTL run; TB permits 200 million cycles')
    ap.add_argument('--sector-load', type=int, choices=(0, 1), default=0)
    ap.add_argument('--coalesce', type=int, choices=(0, 1), default=0)
    ap.add_argument('--coalesce1', dest='coalesce', action='store_const', const=1, help='alias for --coalesce 1')
    ap.add_argument('--seed', type=int, default=1, help='DDR stall seed; real PERF pat1 is deterministic')
    ap.add_argument('--zig', default=str(Path.home() / 'tool/zig-windows-x86_64-0.13.0/zig.exe'))
    ap.add_argument('--iverilog', default=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe')
    ap.add_argument('--vvp', default=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe')
    ap.add_argument('--report', type=Path, default=ROOT / 'logs/perf_destination_chain.json')
    args = ap.parse_args()
    if args.subset > args.live:
        ap.error('subset exceeds real frame live count')
    report = dict(status='FAIL', configuration=vars(args).copy(), cases=[],
                  data_source='Actual elem_step/add/draw/sp_make_words_fx and sprite_batch capture, tick600, pat1',
                  limitations=['Fixed Boss BOSS_INITIAL_Y endpoint (0,-40960), not moving boss capture',
                               'PERF bullets only, excludes Boss/background/HUD and CPU/frontend capture time',
                               'RTL simulation cycles/traffic only, no model-derived FPS or board claim',
                               'Golden is direct real blit_dma_w2, not independent software rasterizer',
                               'Framebuffer starts with deterministic spatial ARGB test pattern, not a captured game background'],
                  ordering='Current MAX uses unchanged capture descriptors one at a time in original order; no tile scheduling/replay',
                  cache_counter_semantics='tile_allocations: valid-tag installation/change observed per slot; manager_read_requests: DDR AR commands; sector_load_requests: single-128bit-beat manager AR; lookup_miss_events: missing-data pair attempts; read/write_hit_pairs: service without preceding pair miss, not pixel-model hit rate',
                  manager_counter_semantics='manager_busy_cycles excludes IDLE/DONE; manager_port_cycles counts transaction-locked DDR ownership; these overlap core stalls, not additive',
                  seed_semantics='Only shared DDR randomized backpressure uses seed; generator is deterministic',
                  cycle_scope='APB descriptor setup + batch config + rendering + dirty flush + all physical B responses')
    report['configuration']['report'] = str(args.report)
    paths = ['scripts/perf/perf_destination_workset.py', 'stream/firmware/foe_sim_soa.c',
             'stream/rtl/sprite_batch.v', 'stream/rtl/blit_dma_w2.v', 'stream/rtl/axi_bridge_w2.v',
             'stream/rtl/perf_destination_cache_w2.v', 'stream/tb/tb_perf_destination_chain.sv',
             'game_center/assets/build/rr_atlas_z.bin']
    try:
        report['provenance'] = {p: sha(ROOT / p) for p in paths}
        with tempfile.TemporaryDirectory(prefix='perf_destination_chain_') as tmp:
            work = Path(tmp)
            cells, atlas = assets()
            captured = capture(work, cells, args.zig, args.iverilog, args.vvp, 1)
            case = next(c for c in captured if c['size'] == args.size and c['live'] == args.live)
            descriptors = case['descriptors'][:args.subset].copy()
            report['capture'] = {k: v for k, v in case.items() if k != 'descriptors'}
            assert len(descriptors) == args.subset
            report['input_validation'] = dict(captured_frame_descriptors=len(case['descriptors']),
                executed_descriptors=len(descriptors), descriptor_words=int(descriptors.size),
                full_frame_selected=(len(descriptors) == len(case['descriptors'])),
                original_prefix_unchanged=bool(np.array_equal(descriptors, case['descriptors'][:args.subset])),
                execution='TB sequential di=0..items-1; no reorder/replay; count asserted for both routes')
            report['descriptor_sha256'] = hashlib.sha256(descriptors.tobytes()).hexdigest()
            init = work / 'init.hex'
            initial = initialize(init, atlas)
            source = (ROOT / 'stream/tb/tb_perf_destination_chain.sv').read_text().replace(
                'parameter integer SLOTS=8;', f'parameter integer SLOTS={args.slots};').replace(
                'parameter integer SECTOR_LOAD=0;', f'parameter integer SECTOR_LOAD={args.sector_load};').replace(
                'parameter integer COALESCE=0;', f'parameter integer COALESCE={args.coalesce};')
            compiled = compile_tb(args.iverilog, work, source, 'tb_perf_destination_chain',
                                  ['perf_destination_cache_w2.v', 'blit_dma_w2.v', 'axi_bridge_w2.v'])
            for fixture in (('current_max',) if args.max_only else ('current_max', 'ordered_alpha_tint')):
                desc = descriptors.copy()
                if fixture == 'ordered_alpha_tint':
                    # Deliberate counterfactual operator/order test, not current PERF performance.
                    desc[:, 19] = 0
                    for i in range(len(desc)):
                        desc[i, 18] = (0xA0FF4080 if i % 2 else 0xA040FF80)
                descpath = work / 'input.hex'
                descpath.write_text('\n'.join(f'{int(w):08x}' for w in desc.ravel()))
                entry = dict(fixture=fixture, runs={})
                report['cases'].append(entry)
                reference = None
                for name, direct, negative in [('direct', 1, 0), ('cache', 0, 0)] + (
                        [('reversed_order_negative', 0, 1)] if fixture == 'ordered_alpha_tint' else []):
                    dump = work / 'pixels.hex'
                    out = execute([args.vvp, str(compiled), f'+INIT={init.as_posix()}',
                                   f'+DESC={descpath.as_posix()}', f'+DUMP={dump.as_posix()}',
                                   f'+ITEMS={args.subset}', f'+SEED={args.seed}',
                                   f'+DIRECT={direct}', f'+NEGATIVE={negative}'], timeout=args.sim_timeout)
                    assert 'PERF_DESTINATION_CHAIN SIM_DONE' in out, out
                    pixels = read_pixels(dump)
                    assert len(pixels) == len(initial)
                    assert pixels[:GUARD_WORDS] == initial[:GUARD_WORDS]
                    assert pixels[-GUARD_WORDS:] == initial[-GUARD_WORDS:]
                    if reference is None:
                        reference = pixels
                    diff = sum(a != b for a, b in zip(reference, pixels))
                    stats = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', '\n'.join(
                        line for line in out.splitlines() if line.startswith(('CHAIN ', 'CORE_SPLIT ', 'CACHE_STATS '))))}
                    stats.update(mismatches=diff, compared_words=len(pixels), guards_unchanged=True,
                                 changed_pixels=sum(a != b for a, b in zip(initial, pixels)), stdout=out)
                    entry['runs'][name] = stats
                    assert (diff > 0 if negative else diff == 0), (fixture, name, diff)
                    assert stats['changed_pixels'] > 0
                    assert stats['aw'] == stats['b']
                    assert stats['logical_inputs'] == args.subset and stats['descriptors'] == args.subset, 'incomplete ordered descriptor execution'
                    args.report.parent.mkdir(parents=True, exist_ok=True)
                    args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
                    print('DESTINATION RUN PASS', fixture, name, {k: v for k, v in stats.items() if k != 'stdout'}, flush=True)
                entry['cache_over_direct_cycles'] = entry['runs']['cache']['full_cycles'] / entry['runs']['direct']['full_cycles']
                for run in entry['runs'].values():
                    run['total_read_bus_bytes'] = run['bg_bytes'] + run['texture_bytes']
                    run['total_ddr_bus_bytes'] = run['total_read_bus_bytes'] + run['write_bus_bytes']
                entry['destination_bus_byte_delta'] = sum(entry['runs']['direct'][k] - entry['runs']['cache'][k] for k in ('bg_bytes', 'write_bus_bytes'))
                # Persist each completed fixture before the next potentially long RTL run.
                args.report.parent.mkdir(parents=True, exist_ok=True)
                args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
        report['status'] = 'PASS'
    except Exception as exc:
        report['error'] = str(exc)
        raise
    finally:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2), encoding='utf-8')
    print('PERF_DESTINATION_CHAIN PASS', args.report)


if __name__ == '__main__':
    main()
