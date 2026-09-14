"""Portable gameplay/visual regressions; no FPGA build or board access."""
import os,subprocess,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
common=['firmware/kit/runtime.c','firmware/kit/visual.c','firmware/kit/data.c','firmware/kit/effects.c']
with tempfile.TemporaryDirectory(prefix='kit-tests-') as directory:
 for name,sources,extra in [('affine',['firmware/affine.c'],['-lm']),('kit_visual',common,[]),('kit_runtime',common,[])]:
  binary=Path(directory)/name
  subprocess.run([os.environ.get('CC','gcc'),'-DKIT_HOST','-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',f'tests/test_{name}.c',*sources,*extra,'-o',str(binary)],cwd=ROOT,check=True)
  subprocess.run([str(binary)],cwd=ROOT,check=True)
