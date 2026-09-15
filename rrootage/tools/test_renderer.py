"""Run renderer and SoC read-arbiter regressions; require explicit PASS markers."""
from pathlib import Path
import os
import subprocess

ROOT=Path(__file__).resolve().parents[1]
MS=Path(os.environ.get('MODELSIM_BIN', 'D:/modelsim_new/win64'))
OUT=ROOT/'logs/perf_20260915'
OUT.mkdir(exist_ok=True)

def run(args,log):
    p=subprocess.run([str(x) for x in args],cwd=ROOT,capture_output=True,text=True,errors='replace')
    log.write_text(p.stdout+p.stderr,encoding='utf-8')
    if p.returncode: raise RuntimeError(str(log))
    return p.stdout+p.stderr

for name,tb,marker,extra in [
    ('pixel_golden','tests/tb_blit_dma_v2.sv','PASS: blit_dma_v2',[]),
    ('pixel_stalls','tests/tb_blit_dma_v2.sv','PASS: blit_dma_v2',['+STALL']),
    ('pipeline','board/tests/tb_blit_dma_v2.sv','ALL PASS',['+STALL'])]:
    lib=OUT/('work_'+name)
    run([MS/'vlib.exe',lib.as_posix()],OUT/(name+'_vlib.txt'))
    run([MS/'vlog.exe','-sv','-work',lib.as_posix(),'rtl/pixel_operator_v2.v',
         'rtl/bg3_engine.v','rtl/affine_sparse.v','rtl/blit_dma_v2.v',tb],OUT/(name+'_compile.txt'))
    text=run([MS/'vsim.exe','-c','-onfinish','exit','-lib',lib.as_posix(),
              'tb_blit_dma_v2',*extra,'-do','run -all; quit -f'],OUT/(name+'_test.txt'))
    if marker not in text or '** Error:' in text or '** Fatal:' in text or 'FAILURES' in text:
        raise RuntimeError('Regression failed: '+name)
    print(name+': PASS')

lib=OUT/'work_mux'
run([MS/'vlib.exe',lib.as_posix()],OUT/'mux_vlib.txt')
run([MS/'vlog.exe','-sv','-work',lib.as_posix(),'rtl/axi_read_mux.v',
     'tests/tb_axi_read_mux.sv'],OUT/'mux_compile.txt')
text=run([MS/'vsim.exe','-c','-onfinish','exit','-lib',lib.as_posix(),
          'tb_axi_read_mux','-do','run -all; quit -f'],OUT/'mux_test.txt')
if 'PASS: axi_read_mux' not in text or '** Error:' in text or '** Fatal:' in text:
    raise RuntimeError('Read-arbiter regression failed')
print('read_arbiter: PASS')

lib=OUT/'work_video'
run([MS/'vlib.exe',lib.as_posix()],OUT/'video_vlib.txt')
run([MS/'vlog.exe','-sv','-work',lib.as_posix(),'rtl/video_scanout.v',
     'rtl/axi_read_mux.v','board/tests/tb_video.sv'],OUT/'video_compile.txt')
text=run([MS/'vsim.exe','-c','-onfinish','exit','-lib',lib.as_posix(),
          'tb_video','-do','run -all; quit -f'],OUT/'video_test.txt')
if 'PASS:' not in text or '** Error:' in text or '** Fatal:' in text:
    raise RuntimeError('Video regression failed')
print('video: PASS')
