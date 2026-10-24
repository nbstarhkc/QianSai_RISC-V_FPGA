#!/usr/bin/env python3
"""Isolated real span producer/pixel_pair/w2 bridge DDR regression; no board use."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]

def tool(name):
    p = shutil.which(name)
    if p:
        return p
    for base in ('D:/iverilog/bin', 'C:/iverilog/bin'):
        p = Path(base) / (name + '.exe')
        if p.exists():
            return str(p)
    raise RuntimeError(f'{name} not found')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seeds', type=int, nargs='+', default=[1, 123, 20261025])
    parser.add_argument('--skip-negative', action='store_true')
    args = parser.parse_args()
    rtl = ROOT / 'stream/rtl'
    original = (rtl / 'perf_span_blitter_w2.v').read_text()
    compiler, runtime = tool('iverilog'), tool('vvp')
    with tempfile.TemporaryDirectory(prefix='perf_span_blitter_') as temp:
        temp = Path(temp)
        def run(source, count, seed, name, pipeline=0):
            image = temp / f'{name}.vvp'
            cmd = [compiler, '-g2012', '-s', 'tb_perf_span_blitter',
                   f'-Ptb_perf_span_blitter.PIX_COUNT={count}',
                   f'-Ptb_perf_span_blitter.PIPELINE={pipeline}',
                   '-I', str(rtl), '-I', str(ROOT / 'rtl'), '-o', str(image),
                   str(source), str(rtl / 'perf_span_stream.v'),
                   str(rtl / 'pixel_pair.v'), str(rtl / 'axi_bridge_w2.v'),
                   str(ROOT / 'vendor/efinix_sim/efx_ram10_lite.v'),
                   str(ROOT / 'vendor/efinix_sim/efx_dpram10_lite.v'),
                   str(ROOT / 'stream/tb/tb_perf_span_blitter.sv')]
            c = subprocess.run(cmd, text=True, capture_output=True, timeout=45)
            if c.returncode:
                raise RuntimeError(c.stdout+c.stderr)
            return subprocess.run([runtime, str(image), f'+SEED={seed}'],
                                  text=True, capture_output=True, timeout=45)
        for pipeline in (0, 1):
            for count in (1, 2):
                for seed in args.seeds:
                    result = run(rtl / 'perf_span_blitter_w2.v', count, seed, f'good{pipeline}_{count}_{seed}', pipeline)
                    print(result.stdout, end='')
                    if result.returncode or 'PASS span blitter' not in result.stdout:
                        raise RuntimeError(result.stdout+result.stderr)
        if not args.skip_negative:
            mutations = {
                'wrong_address': ('assign m_awaddr=base;', 'assign m_awaddr=base+4;'),
                'early_B_completion': ('RESP:if(m_bvalid)begin', 'RESP:if(1\'b1)begin'),
                'lost_pair_tag': ("result_hi==0?4'h8:result_hi", "result_hi==0?4'h0:result_hi"),
                'swapped_source': ('.src0(src_hold[31:0]),.src1(src_hold[63:32])',
                                   '.src0(src_hold[63:32]),.src1(src_hold[31:0])'),
            }
            for name, (before, after) in mutations.items():
                if before not in original:
                    raise RuntimeError(f'missing mutation anchor {name}')
                src = temp / f'{name}.v'
                src.write_text(original.replace(before, after))
                for pipeline in (0, 1):
                    result = run(src, 2, 123, name+str(pipeline), pipeline)
                    if not result.returncode or 'FATAL:' not in result.stdout:
                        raise RuntimeError(f'negative escaped {name} PIPELINE={pipeline}: {result.stdout}')
                    print(f'PASS negative {name} PIPELINE={pipeline}: {result.stdout.splitlines()[0]}')
    print('PASS all span blitter regressions (functional only; no speedup claim)')

if __name__ == '__main__':
    main()
