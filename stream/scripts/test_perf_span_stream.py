#!/usr/bin/env python3
"""Standalone span unit regression; temporary builds only, no FPGA/board use."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def tool(name):
    found = shutil.which(name)
    if found:
        return found
    for base in (Path('D:/iverilog/bin'), Path('C:/iverilog/bin')):
        candidate = base / (name + '.exe')
        if candidate.exists():
            return str(candidate)
    raise SystemExit(f'{name} not found; add Icarus Verilog bin to PATH')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seeds', type=int, nargs='+', default=[1, 123, 20261025])
    parser.add_argument('--skip-negative', action='store_true')
    opts = parser.parse_args()
    compiler, runtime = tool('iverilog'), tool('vvp')
    rtl = ROOT / 'rtl/perf_span_stream.v'
    tb = ROOT / 'tb/tb_perf_span_stream.sv'

    def compile_sim(source, output, mp, op):
        result = subprocess.run([compiler, '-g2012', '-Wall', '-s', 'tb_perf_span_stream',
                                 f'-Ptb_perf_span_stream.MEM_PIXELS={mp}',
                                 f'-Ptb_perf_span_stream.OUTPUT_PIXELS={op}',
                                 '-o', str(output), str(source), str(tb)],
                                capture_output=True, text=True, timeout=30)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        if result.stderr:
            print(result.stderr, end='')

    with tempfile.TemporaryDirectory(prefix='span_unit_') as tmp:
        tmp = Path(tmp)
        for mp, op in ((1, 1), (1, 2), (2, 1), (2, 2)):
            image = tmp / f'span_{mp}_{op}.vvp'
            compile_sim(rtl, image, mp, op)
            for seed in opts.seeds:
                result = subprocess.run([runtime, str(image), f'+SEED={seed}'],
                                        capture_output=True, text=True, timeout=30)
                print(result.stdout, end='')
                if result.returncode or 'PASS span ' not in result.stdout:
                    raise RuntimeError(result.stdout + result.stderr)
        if not opts.skip_negative:
            original = rtl.read_text()
            # Deliberately break UV clipping, signed coordinates, and byte addresses.
            mutations = {
                'wrong_uv_skip': ('next_src<=cmd_payload_addr+left_skip;',
                                  'next_src<=cmd_payload_addr;'),
                'wrong_right_clip': ('clipped_len=SCREEN_WIDTH-clipped_x;',
                                     'clipped_len=SCREEN_WIDTH-clipped_x+1;'),
                'compressed_transparent_positions': ('next_dst<=next_dst+issue_count*4;',
                                                     'next_dst<=next_dst+issue_count;'),
                'wrong_odd_rom_lane': ('pending_odd<=MEM_PIXELS==2 && next_src[0];',
                                       'pending_odd<=0;'),
            }
            for name, (before, after) in mutations.items():
                if before not in original:
                    raise RuntimeError(f'mutation anchor missing: {name}')
                source = tmp / f'{name}.v'
                source.write_text(original.replace(before, after))
                image = tmp / f'{name}.vvp'
                compile_sim(source, image, 2, 2)
                result = subprocess.run([runtime, str(image), '+SEED=123'],
                                        capture_output=True, text=True, timeout=30)
                if result.returncode == 0 or 'FATAL:' not in result.stdout:
                    raise RuntimeError(f'negative escaped scoreboard: {name}\n{result.stdout}')
                print(f'PASS negative {name}: {result.stdout.splitlines()[0]}')
    print('PASS all standalone span regressions (no integration/FPS claim)')


if __name__ == '__main__':
    main()
