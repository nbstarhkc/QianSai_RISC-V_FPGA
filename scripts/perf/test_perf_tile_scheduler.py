"""Functional scheduler-only regression; no core, FPGA build, firmware or board.
Uses actual EFX synchronous RAM simulation, ready stalls and delayed completions.
Python signed int64 reference first, then low32 (never float/UV remapping).
Scan cost is printed, not treated as an optimized tile performance result.
"""
from pathlib import Path
import argparse
import os
import random
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
MASK = (1 << 32) - 1


def signed(x):
    return x if x < (1 << 31) else x - (1 << 32)


def descriptor(rng, x, y, w, h, stride=2560):
    d = [4, 0x300000, 0x100000 + y * stride + x * 4, w, h,
         0, stride, 0, 0, rng.getrandbits(16), rng.getrandbits(32),
         (rng.randint(1, 64) << 16) | rng.randint(1, 64)]
    d += [rng.getrandbits(32) for _ in range(8)]
    return d


def reference(descs, width, height, stride, fb=0x100000, tile_width=16):
    events = []
    for ty in range(0, height, 16):
        for tx in range(0, width, tile_width):
            clipped = []
            for d in descs:
                y, rem = divmod(d[2] - fb, stride)
                x = rem // 4
                lx, ly = max(x, tx), max(y, ty)
                rx, ry = min(x + d[3], tx + tile_width), min(y + d[4], ty + 16)
                if lx >= rx or ly >= ry:
                    continue
                dx, dy = lx - x, ly - y
                q = d[:]
                q[2:5] = [fb + ly * stride + lx * 4, rx - lx, ry - ly]
                # All operations fit signed64: delta <=2048, signed32 terms.
                u64 = signed(d[12]) + dx * signed(d[14]) + dy * signed(d[16])
                v64 = signed(d[13]) + dx * signed(d[15]) + dy * signed(d[17])
                assert -(1 << 63) <= u64 < (1 << 63)
                assert -(1 << 63) <= v64 < (1 << 63)
                q[12], q[13] = u64 & MASK, v64 & MASK
                clipped.append(q)
            if clipped:
                events.append((1 << 56) | (ty << 16) | tx)
                for q in clipped:
                    events.extend((2 << 56) | (i << 32) | v for i, v in enumerate(q))
                # Management token: 0x01 preload, 0x03 flush.
                events.append((3 << 56) | (ty << 16) | tx)
    events.append(3 << 56)
    return events


def vectors(maximum, seed):
    rng = random.Random(seed)
    cases = []
    # Fullscreen and partial edge tiles, same-pixel overlap, asymmetric UV,
    # negative coefficients and intentional 32-bit multiply/add wrap.
    ds = [descriptor(rng, 1, 2, 37, 30), descriptor(rng, 15, 15, 19, 18),
          descriptor(rng, 639, 359, 1, 1), descriptor(rng, 0, 0, 640, 360)]
    ds[0][12:18] = [0x7fffffff, 0x80000000, 0x7fffffff,
                        0x80000001, 0x87654321, 0x76543210]
    cases.append((640, 360, 2560, ds, 0))
    # Dense MAX descriptors, repeated tile overlaps expose any input reorder.
    ds = [descriptor(rng, rng.randrange(27), rng.randrange(23), 1, 1, 2560)
          for _ in range(maximum)]
    for d in ds:
        x = ((d[2] - 0x100000) % 2560) // 4
        y = (d[2] - 0x100000) // 2560
        d[3], d[4] = rng.randint(1, 31-x), rng.randint(1, 29-y)
    cases.append((31, 29, 2560, ds, 0))
    for _ in range(8):
        width, height = rng.randint(17, 77), rng.randint(17, 61)
        stride = 2560
        ds = []
        for _ in range(rng.randint(1, min(maximum, 20))):
            x, y = rng.randrange(width), rng.randrange(height)
            ds.append(descriptor(rng, x, y, rng.randint(1, width-x),
                                 rng.randint(1, height-y), stride))
        cases.append((width, height, stride, ds, 0))
    good = descriptor(rng, 3, 4, 20, 22)
    # Reject a valid prefix + illegal last descriptor before any tile preload.
    for idx, val in [(0, 3), (2, 0x100001), (3, 0), (4, 0xffffffff),
                     (6, 64), (11, 0), (1, 0x100000), (1, 0xcffffc)]:
        bad = good[:]
        bad[idx] = val
        cases.append((640, 360, 2560, [good, bad], 1))
    cases.append((640, 360, 2560, [good] * (maximum + 1), 1))
    cases.append((640, 360, 2560, [good] * (maximum + 5), 1))
    cases.append((640, 360, 2559, [good], 1))
    cases.append((640, 360, 2564, [good], 1))
    cases.append((31, 29, 124, [descriptor(rng, 0, 0, 1, 1, 124)], 1))
    cases.append((641, 360, 2560, [good], 1))
    cases.append((640, 361, 2560, [good], 1))
    # Full32 decode: offsets in stride padding and extreme invalid offsets
    # must not alias into a valid tile after narrowing UV delta operands.
    for dst in [0x100000 + 2556, 0xfffffffC, 0x0ffffc]:
        bad = good[:]
        bad[2] = dst
        cases.append((31, 29, 2560, [good, bad], 1))
    # Last asserted on a non-20 boundary, with a complete valid prefix.
    cases.append((640, 360, 2560, [good, good[:7]], 1))
    return cases


def write_vectors(directory, maximum, seed, tile_width=16):
    source, expected = directory / 'input.txt', directory / 'expected.txt'
    events = []
    with source.open('w') as f:
        for width, height, stride, ds, error in vectors(maximum, seed):
            words = [v for d in ds for v in d]
            f.write(f'100000 {stride:x} {width:x} {height:x} {len(words)} {error}\n')
            f.writelines(f'{v:08x}\n' for v in words)
            events.extend([(3 << 56) | 1] if error else reference(ds, width, height, stride, tile_width=tile_width))
    expected.write_text(''.join(f'{v:016x}\n' for v in events))
    return source, expected, events


def run(cmd, cwd):
    result = subprocess.run([str(c) for c in cmd], cwd=cwd, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
    if result.returncode:
        raise RuntimeError(result.stdout)
    return result.stdout


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--tile-width', type=int, choices=[16, 32], default=16)
    p.add_argument('--seeds', type=int, default=3)
    p.add_argument('--max-sprites', type=int, choices=[64, 256], default=64)
    p.add_argument('--fast', action='store_true', help='always-ready output and one-cycle target/core completion')
    p.add_argument('--legacy-replay', action='store_true', help='two cycles per RAM word, no read/output overlap')
    p.add_argument('--reference', action='store_true', help='disable metadata/batch bbox pruning')
    args = p.parse_args()
    vlog, vsim = shutil.which('vlog'), shutil.which('vsim')
    iv, vvp = shutil.which('iverilog'), shutil.which('vvp')
    if not ((iv and vvp) or (vlog and vsim)):
        raise SystemExit('Need Icarus (iverilog/vvp) or ModelSim (vlog/vsim) on PATH')
    with tempfile.TemporaryDirectory(prefix='perf_scheduler_') as tmp:
        work = Path(tmp)
        files = [ROOT/'vendor/efinix_sim/efx_ram10_lite.v',
                 ROOT/'stream/rtl/efx_bram_sdp.v',
                 ROOT/'stream/rtl/perf_tile_scheduler.v',
                 ROOT/'stream/tb/tb_perf_tile_scheduler.sv']
        if iv and vvp:
            exe = work/'test.vvp'
            run([iv, '-g2012', '-s', 'tb_perf_tile_scheduler',
                 f'-Ptb_perf_tile_scheduler.MAX_SPRITES={args.max_sprites}',
                 f'-Ptb_perf_tile_scheduler.USE_METADATA={int(not args.reference)}',
                 f'-Ptb_perf_tile_scheduler.PIPE_REPLAY={int(not args.legacy_replay)}',
                 f'-Ptb_perf_tile_scheduler.TILE_W={args.tile_width}',
                 '-I', ROOT/'stream/rtl', '-o', exe, *files], work)
            sim = [vvp, exe]
        else:
            run([str(Path(vlog).with_name('vlib.exe' if os.name == 'nt' else 'vlib')), 'work'], work)
            run([vlog, '-sv', '+incdir+' + str(ROOT/'stream/rtl'), *files], work)
            sim = [vsim, '-c', '-quiet', f'-gMAX_SPRITES={args.max_sprites}',
                   f'-gUSE_METADATA={int(not args.reference)}',
                   f'-gPIPE_REPLAY={int(not args.legacy_replay)}',
                   f'-gTILE_W={args.tile_width}',
                   'work.tb_perf_tile_scheduler', '-do', 'run -all; quit -f']
        for seed in range(1, args.seeds + 1):
            src, exp, events = write_vectors(work, args.max_sprites, seed, args.tile_width)
            plus = [f'+INPUT={src.as_posix()}', f'+EXPECTED={exp.as_posix()}', f'+SEED={seed}']
            if args.fast:
                plus.append('+FAST')
            output = run([*sim, *plus], work)
            if 'PASS scheduler' not in output or 'FAIL' in output or 'Fatal' in output:
                raise RuntimeError(output)
            print('\n'.join(line for line in output.splitlines() if 'PASS scheduler' in line or 'STATE ' in line))
            if seed == 1:
                for name in ['wrong_uv', 'wrong_order']:
                    mutated = events[:]
                    if name == 'wrong_uv':
                        at = next(i for i, v in enumerate(mutated) if v >> 56 == 2 and (v >> 32) & 31 == 12)
                        mutated[at] ^= 1
                    else:
                        starts = [i for i, v in enumerate(mutated) if v >> 56 == 2 and (v >> 32) & 31 == 0]
                        a = next(i for i in starts if i + 20 in starts)
                        mutated[a:a+40] = mutated[a+20:a+40] + mutated[a:a+20]
                    exp.write_text(''.join(f'{v:016x}\n' for v in mutated))
                    try:
                        negative = run([*sim, *plus], work)
                    except RuntimeError as e:
                        negative = str(e)
                    if 'FAIL event=' not in negative:
                        raise RuntimeError(f'Negative control {name} did not trip scoreboard:\n{negative}')
                    print(f'PASS negative control {name}: scoreboard rejected mutation')
    print('Bounded bbox-pruned scheduler; reference A/B available. No final optimized/PnR/core/board claim.')


if __name__ == '__main__':
    main()
