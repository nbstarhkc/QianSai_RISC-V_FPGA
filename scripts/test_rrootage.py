"""Run original rRootage game + real main-engine adapter with sanitizers (WSL)."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
RR=ROOT/'game_center/firmware/rrootage'
with tempfile.TemporaryDirectory(prefix='rr-test-') as tmp:
    tmp=Path(tmp)
    opts=['-DKIT_HOST','-DRR_HOST_TEST','-D_GNU_SOURCE','-g','-O1','-fno-pie','-no-pie',
          '-ffunction-sections','-fdata-sections','-fno-builtin',
          '-fsanitize=address,undefined','-fno-sanitize-recover=all',
          '-I'+str(RR),'-Ifirmware','-Igame_center/firmware',
          '-Iembedded_sw/soc/bsp/efinix/EfxSapphireSoc/include']
    # RR_TEST_EXTRA lets the same run be repeated with a different line-math
    # implementation (e.g. -DRR_LEGACY_LINEMATH) so the emitted command stream
    # can be compared hash-for-hash.
    opts += [t for t in os.environ.get('RR_TEST_EXTRA','').split() if t]
    objs=[]
    for name in ('bml_vm','foe_sim','player_sim','shot_sim','frag_sim','draw2_sim','letter_sim','frame_sim','rr_format','rr_bench'):
        obj=tmp/(name+'.o');objs.append(str(obj))
        subprocess.run(['gcc',*opts,'-DRR_BOARD','-DRR_GAME_CENTER','-Dscore=rr_score',
                        '-include',str(RR/'rr_board.h'),'-c',str(RR/(name+'.c')),'-o',str(obj)],cwd=ROOT,check=True)
    asm=tmp/'assets.S'
    asm.write_text('\n'.join(f'.section .rodata\n.global _binary_rr_{n}_z_bin_start\n'
        f'_binary_rr_{n}_z_bin_start:\n.incbin "game_center/assets/build/rr_{n}_z.bin"\n'
        f'.global _binary_rr_{n}_z_bin_end\n_binary_rr_{n}_z_bin_end:' for n in ('atlas','barrage'))+
        '\n.section .note.GNU-stack,"",@progbits\n')
    binary=tmp/'rr'
    subprocess.run(['gcc',*opts,'tests/test_rrootage.c',*objs,str(asm),
                    '-Wl,--gc-sections,-Ttext-segment=0x10000000','-lm','-lz','-o',str(binary)],cwd=ROOT,check=True)
    subprocess.run([str(binary)],cwd=ROOT,check=True,timeout=180)
