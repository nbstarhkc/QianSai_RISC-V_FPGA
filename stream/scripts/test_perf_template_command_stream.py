#!/usr/bin/env python3
"""Verify byte-ROM parser against BOTH real shape0 phase0 32-angle resources."""
import json
import struct
import subprocess
import re
import sys
import tempfile
from pathlib import Path
sys.dont_write_bytecode = True
from test_perf_span_stream import tool, ROOT


def oracle(blob, meta):
    lines = []
    runs = 0
    # Entire angle bank at each edge and full center, plus signed offscreen origins.
    positions = [(320, 180), (176, 180), (463, 180), (320, 0), (320, 359),
                 (-32768, 20), (32767, 20), (320, -32768), (320, 32767)]
    for ox, oy in positions:
        for angle in range(32):
            off, nbytes, nruns, cropx, cropy, reserved = struct.unpack_from('<IIHhhH', blob, angle*16)
            assert reserved == 0
            ptr = meta['run_blob_offset'] + off
            end = ptr + nbytes
            commands = []
            for _ in range(nruns):
                y, x, count = struct.unpack_from('<BBH', blob, ptr)
                start = ptr + 4
                # Independent enumerate-and-filter oracle; not parser clip arithmetic.
                visible = [(j, value) for j, value in enumerate(blob[start:start+count])
                           if 176 <= ox+cropx+x+j < 464 and 0 <= oy+cropy+y < 360]
                if visible:
                    first = visible[0][0]
                    commands.append((cropx+x+first, cropy+y, len(visible), start+first,
                                     [value for _, value in visible]))
                ptr = start + count
                runs += 1
            assert ptr == end
            lines.append(f'{angle} {ox} {oy} {angle%4} {len(commands)}')
            for dx, dy, count, addr, values in commands:
                lines.append(f'{dx} {dy} {count} {addr}')
                lines.extend(map(str, values))
    return '\n'.join(lines) + '\n', runs


def main():
    compiler, runtime = tool('iverilog'), tool('vvp')
    rtl = ROOT / 'rtl/perf_template_command_stream.v'
    tb = ROOT / 'tb/tb_perf_template_command_stream.sv'
    assets = ROOT.parent / 'logs/perf_prerotated_templates'
    with tempfile.TemporaryDirectory(prefix='template_parser_') as tmp:
        tmp = Path(tmp)
        fixtures = []
        for size in (16, 14):
            stem = assets / f'shape0_size{size}_a32'
            blob = stem.with_suffix('.bin').read_bytes()
            meta = json.loads(Path(str(stem)+'_format.json').read_text())
            assert len(blob) == meta['total_bytes']
            rom = tmp / f'rom{size}.mem'
            rom.write_text(''.join(f'{byte:02x}\n' for byte in blob + bytes(8192-len(blob))))
            expected, runs = oracle(blob, meta)
            gold = tmp / f'oracle{size}.txt'
            gold.write_text(expected)
            fixtures.append((size, rom, gold, meta))
            print(f'fixture size={size} bytes={len(blob)} oracle_raw_runs={runs}')

        def compile_sim(source, image, limit, prefetch=0, delay=0, error=0):
            subprocess.run([compiler, '-g2012', '-Wall', '-s', 'tb_perf_template_command_stream',
                            f'-Ptb_perf_template_command_stream.RUN_LIMIT={limit}',
                            f'-Ptb_perf_template_command_stream.PREFETCH={prefetch}',
                            f'-Ptb_perf_template_command_stream.FIXED_DELAY={delay}',
                            f'-Ptb_perf_template_command_stream.INJECT_ERROR={error}',
                            '-o', str(image), str(source), str(tb)], check=True, timeout=30)

        for size, rom, gold, meta in fixtures:
            metrics = {}
            for prefetch in (0, 1):
                for delay in (0, 24):
                    image = tmp / f'parser{size}_{prefetch}_{delay}.vvp'
                    compile_sim(rtl, image, meta['palette_offset'], prefetch, delay)
                    for seed in ((1, 123, 20261025) if delay == 0 else (123,)):
                        result = subprocess.run([runtime, str(image), f'+ROM={rom}', f'+ORACLE={gold}', f'+SEED={seed}'],
                                                capture_output=True, text=True, timeout=30)
                        print(result.stdout, end='')
                        if result.returncode or 'PASS parser ' not in result.stdout:
                            raise RuntimeError(result.stdout + result.stderr)
                        if delay:
                            metrics[prefetch] = int(re.search(r'METRIC .*?cycles=(\d+)', result.stdout)[1])
            saved = metrics[0] - metrics[1]
            if saved <= 0:
                raise RuntimeError('lookahead failed controlled overlap performance test')
            print(f'CONTROLLED size={size} baseline={metrics[0]} lookahead={metrics[1]} saved={saved} ({100*saved/metrics[0]:.2f}%), synthetic span delay=24, NOT full-chain/FPS')
            for delay in (2, 7, 24):
                image = tmp / f'error{size}_{delay}.vvp'
                compile_sim(rtl, image, meta['palette_offset'], 1, delay, 1)
                result = subprocess.run([runtime, str(image), f'+ROM={rom}', f'+ORACLE={gold}'],
                                        capture_output=True, text=True, timeout=30)
                print(result.stdout, end='')
                if result.returncode or 'PASS parser injected span error' not in result.stdout:
                    raise RuntimeError(result.stdout + result.stderr)
        original = rtl.read_text()
        for name, before, after in (
            ('wrong_payload_offset', 'payload<=run_ptr+4+skip;', 'payload<=run_ptr+3+skip;'),
            ('wrong_relative_offset', 'run_ptr<=RUN_BLOB_OFFSET+relative_offset;', 'run_ptr<=relative_offset;'),
            ('wrong_cross_word_header', 'header_window[127:64]<=rom_rsp_data;', 'header_window[127:64]<=0;'),
            ('wrong_run_stride', 'run_ptr<=run_ptr+4+raw_count;', 'run_ptr<=run_ptr+4+raw_count+1;'),
            ('wrong_clip_skip', 'payload<=run_ptr+4+skip;', 'payload<=run_ptr+4;'),
            ('early_next_command', 'state==EMIT && !span_busy && !deferred_error', 'state==EMIT && !deferred_error'),
            ('swallowed_span_error', 'if(span_done_error)deferred_error<=1;', 'if(span_done_error)deferred_error<=0;'),
        ):
            assert before in original
            source = tmp / f'{name}.v'
            source.write_text(original.replace(before, after))
            image = tmp / f'{name}.vvp'
            compile_sim(source, image, fixtures[0][3]['palette_offset'], 1, 24,
                        int(name == 'swallowed_span_error'))
            result = subprocess.run([runtime, str(image), f'+ROM={fixtures[0][1]}', f'+ORACLE={fixtures[0][2]}'],
                                    capture_output=True, text=True, timeout=30)
            if not result.returncode or 'FATAL:' not in result.stdout:
                raise RuntimeError(f'negative escaped: {name}')
            print(f'PASS negative {name}: {result.stdout.splitlines()[0]}')
    print('PASS real-bank parser regression; no ARGB expansion, no board/integration/FPS claim')


if __name__ == '__main__':
    main()
