#!/usr/bin/env python3
"""Host build+test for stream/ (run under WSL or any gcc)."""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = [
    ROOT / 'src/bullet_soa.c',
    ROOT / 'src/collide.c',
    ROOT / 'src/motion.c',
    ROOT / 'src/drawlist.c',
    ROOT / 'src/emit.c',
    ROOT / 'src/foe_soa.c',
    ROOT / 'src/entity_soa.c',
    ROOT / 'tests/test_soa.c',
]
INC = str(ROOT / 'include')
OUT = ROOT / ('build/test_soa.exe' if sys.platform == 'win32' else 'build/test_soa')
OUT.parent.mkdir(exist_ok=True)
cmd = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
    *[str(s) for s in SRC],
    '-lm', '-o', str(OUT),
]
print('+', ' '.join(cmd))
subprocess.run(cmd, check=True)
subprocess.run([str(OUT)], check=True)
print('build+test ok')

parity = ROOT / ('build/test_foe_parity.exe' if sys.platform == 'win32' else 'build/test_foe_parity')
cmd_p = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
    ROOT / 'src/bullet_soa.c', ROOT / 'src/collide.c', ROOT / 'src/motion.c',
    ROOT / 'src/drawlist.c', ROOT / 'src/foe_soa.c', ROOT / 'src/entity_soa.c',
    ROOT / 'tests/test_foe_parity.c',
    '-lm', '-o', str(parity),
]
print('+', ' '.join(str(x) for x in cmd_p))
subprocess.run(cmd_p, check=True)
subprocess.run([str(parity)], check=True)
print('foe parity ok')

rr = ROOT / ('build/test_rr_rt.exe' if sys.platform == 'win32' else 'build/test_rr_rt')
cmd_r = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
    ROOT / 'src/bullet_soa.c', ROOT / 'src/collide.c', ROOT / 'src/motion.c',
    ROOT / 'src/drawlist.c', ROOT / 'src/foe_soa.c', ROOT / 'src/entity_soa.c',
    ROOT / 'src/rr_rt.c',
    ROOT / 'tests/test_rr_rt.c',
    '-lm', '-o', str(rr),
]
print('+', ' '.join(str(x) for x in cmd_r))
subprocess.run(cmd_r, check=True)
subprocess.run([str(rr)], check=True)
print('rr_rt ok')

mx = ROOT / ('build/test_maxarch.exe' if sys.platform == 'win32' else 'build/test_maxarch')
cmd_m = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
    ROOT / 'src/max_soa.c', ROOT / 'src/max_step.c', ROOT / 'src/max_draw.c',
    ROOT / 'src/max_emit.c', ROOT / 'src/max_hal.c',
    ROOT / 'tests/test_maxarch.c',
    '-lm', '-o', str(mx),
]
print('+', ' '.join(str(x) for x in cmd_m))
subprocess.run(cmd_m, check=True)
subprocess.run([str(mx)], check=True)
print('maxarch ok')

rb = ROOT / ('build/rr_bench_soa.exe' if sys.platform == 'win32' else 'build/rr_bench_soa')
cmd_rb = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
    ROOT / 'src/bullet_soa.c', ROOT / 'src/collide.c', ROOT / 'src/motion.c',
    ROOT / 'src/drawlist.c', ROOT / 'src/emit.c', ROOT / 'src/foe_soa.c',
    ROOT / 'tests/rr_bench_soa.c',
    '-lm', '-o', str(rb),
]
print('+', ' '.join(str(x) for x in cmd_rb))
subprocess.run(cmd_rb, check=True)
subprocess.run([str(rb)], check=True)
print('rr_bench_soa ok')

bench = ROOT / ('build/bench_storm.exe' if sys.platform == 'win32' else 'build/bench_storm')
cmd_b = [
    'gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
    f'-I{INC}', '-D_GNU_SOURCE',
        ROOT / 'src/bullet_soa.c', ROOT / 'src/collide.c', ROOT / 'src/motion.c',
    ROOT / 'src/drawlist.c', ROOT / 'src/emit.c', ROOT / 'src/foe_soa.c',
    ROOT / 'src/entity_soa.c', ROOT / 'tests/bench_storm.c',
    '-lm', '-o', str(bench),
]
print('+', ' '.join(str(x) for x in cmd_b))
subprocess.run(cmd_b, check=True)
try:
    subprocess.run([str(bench)], check=True)
except subprocess.CalledProcessError as e:
    # Windows MinGW builds of bench_storm have crashed with STATUS_ILLEGAL_INSTRUCTION
    # on some hosts; test_soa is the gate. Keep the binary for WSL reruns.
    print(f'bench_storm exit {e.returncode} (non-fatal; test_soa already PASS)')
    raise SystemExit(0)
