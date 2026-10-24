"""Portable gameplay/visual regressions; no FPGA build or board access."""
import os,subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
common=['firmware/kit/runtime.c','firmware/kit/math.c','firmware/kit/visual.c','firmware/kit/data.c','firmware/kit/effects.c']
with tempfile.TemporaryDirectory(prefix='kit-tests-') as directory:
 binary=Path(directory)/'memory'
 subprocess.run([os.environ.get('CC','gcc'),'-std=c11','-O2','-g','-Wall','-Wextra','-Werror',
  '-fno-builtin','-Dmemcpy=firmware_memcpy','-Dmemset=firmware_memset','-Dmemmove=firmware_memmove',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all','tests/test_memory.c','firmware/memory.c',
  '-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
 binary=Path(directory)/'game_input'
 subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
  '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
  '-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include','-I','game_center/firmware',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all','tests/test_game_input.c',
  *common,'firmware/kit/demo.c','firmware/affine.c','-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
 binary=Path(directory)/'storm'
 subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
  '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
  '-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include','-I','game_center/firmware',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all','tests/test_storm.c',
  *common,'firmware/kit/demo.c','firmware/affine.c','-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
 binary=Path(directory)/'realtime'
 subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all',
  'tests/test_realtime.c','firmware/realtime.c',*common,'firmware/affine.c','-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
 # Compare the actual world renderer with its software reference and verify
 # both bounded tile-list fallback paths without dropping any draw command.
 binary=Path(directory)/'world_render'
 subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
  '-ffunction-sections','-fdata-sections','-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie',
  '-Wl,--gc-sections,-Ttext-segment=0x10000000,-z,noexecstack','tests/test_world_render.c',
  'firmware/render.c','firmware/tile.c','firmware/affine.c','firmware/locale/font_zh.c',
  'firmware/locale/font_big.c',*common,'firmware/kit/demo.c',
  'firmware/kit/atlas.S','firmware/kit/player_frames.S','firmware/kit/ground.S','firmware/kit/effects_pixels.S',
  '-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
 for name,sources,extra in [('kit_math',['firmware/kit/math.c'],[]),('affine',['firmware/affine.c'],['-lm']),('kit_visual',common+['firmware/affine.c'],[]),('kit_runtime',common+['firmware/affine.c'],[]),('kit_balance',common+['firmware/affine.c'],[]),('kit_orbit',common+['firmware/affine.c'],[])]:
  binary=Path(directory)/name
  subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',f'tests/test_{name}.c',*sources,*extra,'-o',str(binary)],cwd=ROOT,check=True)
  subprocess.run([str(binary)],cwd=ROOT,check=True)
 # Execute the actual renderer against a software pixel reference. Keep the
 # executable away from the fixed low DDR addresses used by the MMIO renderer.
 binary=Path(directory)/'gem_render'
 subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
  '-ffunction-sections','-fdata-sections','-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include',
  '-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie',
  '-Wl,--gc-sections,-Ttext-segment=0x10000000,-z,noexecstack','tests/test_gem_render.c',
  'firmware/affine.c','firmware/kit/data.c','firmware/kit/atlas.S','-o',str(binary)],cwd=ROOT,check=True)
 subprocess.run([str(binary)],cwd=ROOT,check=True)
