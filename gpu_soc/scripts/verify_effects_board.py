"""Capture nine source skill galleries and compare an identical frozen stress scene.
Use after a fresh application load with V already showing BothSide (gallery 0).
All captures perform full 32-bit software/hardware comparison. No synthesis/Flash.
"""
import argparse,json,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
NAMES=['bothside','bouncing','chain','circular_attack','circular_motion','four_corner','inside_scope','random','to_nearest']
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--prefix',default='affine',help='artifact name prefix; first capture must be PREFIX_00_bothside')
ap.add_argument('--benchmark-only',action='store_true',help='retain existing gallery captures; repeat only the fixed scene timing')
ap.add_argument('--gallery-only',action='store_true',help='capture the nine galleries without a cache benchmark')
args=ap.parse_args();prefix=args.prefix

def run(name,*args):
 output=ROOT/'logs'/f'{name}.log'
 with output.open('w',encoding='utf8') as log:
  subprocess.run([sys.executable,str(ROOT/'scripts/dev.py'),'--attach',*args],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,check=True)
 raw=(ROOT/'logs/dev_uart.log').read_text(encoding='utf8');(ROOT/'logs'/f'{name}_uart.log').write_text(raw,encoding='utf8')
 if 'FAIL=' in raw:raise RuntimeError('Board failed: '+name)
 errors=[int(v,16) for v in re.findall(r'(?:underflow|axi_errors)=([0-9a-f]{8})',raw)]
 if not errors or any(errors):raise RuntimeError('Scanout/AXI errors: '+name)

def check_frame(stem):
 path=ROOT/'logs/frames'/stem
 audit=path.with_suffix('.audit.log').read_text(encoding='utf8')
 if 'AUDIT total=00000000' not in audit:raise RuntimeError('Pixel audit: '+str(path))
 if not path.with_suffix('.bmp').is_file():raise RuntimeError('Missing framebuffer capture')
 print('PASS frame',stem,flush=True)

check_frame(f'{prefix}_00_bothside')
for i in range(1,9):
 name=f'{prefix}_{i:02d}_{NAMES[i]}'
 if not args.benchmark_only:
  run(name,'--send','V','--observe','3','--grab','--out',str(ROOT/'logs/frames'/f'{name}.bmp'))
 check_frame(name)
if args.gallery_only:
 print('PASS: all 9 skill galleries and full pixel audits',flush=True)
 raise SystemExit(0)
# Twenty-four seconds per mode includes at least four complete stable reports
# even when the no-cache reference needs four VBlanks per rendered frame.
run(f'{prefix}_final_benchmark','--observe','72','--keys','0:B,24:U,48:U','--grab','--out',str(ROOT/'logs/frames'/f'{prefix}_final_stress.bmp'))
check_frame(f'{prefix}_final_stress')
subprocess.run([sys.executable,str(ROOT/'scripts/analyze_affine_benchmark.py'),str(ROOT/'logs'/f'{prefix}_final_benchmark_uart.log'),'--out',str(ROOT/'logs'/f'{prefix}_final_benchmark.json')],cwd=ROOT,check=True)
result=json.loads((ROOT/'logs'/f'{prefix}_final_benchmark.json').read_text())
if any(result['groups'].get(k,{}).get('samples',0)<4 for k in ['cache','reload_each_command']):raise RuntimeError('Too few stable comparison samples')
print('PASS: all 9 skill galleries, frozen 384-enemy stress frame, pixel audits and hardware counters',flush=True)
