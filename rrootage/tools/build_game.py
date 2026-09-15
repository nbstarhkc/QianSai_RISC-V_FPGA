"""Reproducible hard-float Sapphire application build (no FPGA/Flash writes)."""
import argparse
import os
from pathlib import Path
import subprocess
import shlex
import json
import hashlib

ROOT = Path(__file__).resolve().parents[1]

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', default='game')
    ap.add_argument('--opt', choices=['Os', 'O2', 'O3'], default='O2')
    ap.add_argument('--stage', type=int, default=3)
    ap.add_argument('--mode', type=int, default=0)
    ap.add_argument('--bake', action='store_true')
    ap.add_argument('--modes', default='normal,reversible,morph,simple,morph_heavy,psy')
    ap.add_argument('--define', action='append', default=[])
    a = ap.parse_args()
    tc = Path(os.environ.get('EFINITY_RISCV_TOOLCHAIN', r'D:\Efinity\efinity-riscv-ide-2026.1\toolchain\bin'))
    def run(args):
        subprocess.run([str(x) for x in args], cwd=ROOT, check=True)
    if a.bake:
        import sys
        run([sys.executable, 'tools/bake_board_assets.py', '--modes', a.modes])
    build = Path('firmware/build')
    (ROOT / build).mkdir(exist_ok=True)
    gcc = tc / 'riscv-none-elf-gcc.exe'
    objcopy = tc / 'riscv-none-elf-objcopy.exe'
    flags = ['-march=rv32imf_zicsr_zifencei', '-mabi=ilp32f', '-ffp-contract=off', '-' + a.opt]
    flags += shlex.split(os.environ.get('RR_EXTRA_CFLAGS',''))
    objs = []
    for name in ['atlas_blob', 'barrage_blob']:
        obj = build / (a.out + '_' + name + '.o')
        run([objcopy, '-I', 'binary', '-O', 'elf32-littleriscv', '-B', 'riscv',
             'firmware/assets/' + name + '.bin', obj])
        objs.append(obj)
    start = build / (a.out + '_start.o')
    run([gcc, *flags, '-c', 'firmware/start_app.S', '-o', start])
    src = ['firmware/blit2.c', 'firmware/blit2_hal_rv.c', 'firmware/nosys_stubs.c',
           'firmware/rr_board.c'] + ['sim/' + n + '.c' for n in
           ['bml_vm','foe_sim','player_sim','shot_sim','frag_sim','draw2_sim','letter_sim','frame_sim']]
    elf = build / (a.out + '.elf')
    identity = hashlib.sha256()
    for item in sorted(set(src + [str(p) for p in (ROOT/'sim').glob('*.h')] +
                           ['sim/boss_sim.c','firmware/rr_board.h','firmware/blit2.h',
                            'firmware/assets/atlas_blob.bin','firmware/assets/barrage_blob.bin'])):
        identity.update((ROOT/item).read_bytes())
    identity.update(json.dumps([flags,a.define,a.stage,a.mode]).encode())
    build_id=identity.hexdigest()[:16]
    run([gcc, *flags, '-ffreestanding', '-fno-builtin', '-fno-pic', '-msmall-data-limit=0',
         '-Wall', '-Wextra', '-Wno-unused-parameter', '-nostartfiles', '-DRR_BOARD',
         '-DRR_STAGE=' + str(a.stage), '-DRR_MODE=' + str(a.mode),
         '-DRR_BUILD_ID="' + build_id + '"',
         *['-D' + d for d in a.define], '-include', 'firmware/rr_board.h',
         '-I', 'firmware', '-I', 'firmware/assets', '-I', 'sim', '-I', 'board/bsp/include',
         *src, start, *objs, '-Wl,--no-relax', '-Wl,-T,firmware/link_app.ld',
         '-Wl,-Map,' + str(build / (a.out + '.map')), '-lc', '-lm', '-lgcc', '-o', elf])
    run([tc / 'riscv-none-elf-size.exe', elf])
    run([objcopy, '-O', 'binary', elf, build / (a.out + '.bin')])
    manifest = {'build_id':build_id,'flags':flags,'defines':a.define,'stage':a.stage,'mode':a.mode,
                'sha256':hashlib.sha256((ROOT/build/(a.out+'.bin')).read_bytes()).hexdigest()}
    (ROOT/build/(a.out+'.json')).write_text(json.dumps(manifest,indent=2),encoding='utf-8')

if __name__ == '__main__':
    main()
