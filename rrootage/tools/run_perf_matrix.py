"""Serialized JTAG/UART fixed-step runs. Abort immediately on invalid pixels/status."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
from analyze_perf import read

ROOT=Path(__file__).resolve().parents[1]
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--bit',required=True)
ap.add_argument('--configs',default='0,1,3,7')
ap.add_argument('--scenes',default='0,1')
ap.add_argument('--repeats',type=int,default=3)
ap.add_argument('--app',default='firmware/build/replay_config.bin')
ap.add_argument('--out',default='logs/perf_20260915/matrix')
args=ap.parse_args()
out=ROOT/args.out;out.mkdir(parents=True,exist_ok=True)
for dense in map(int,args.scenes.split(',')):
    baseline=None
    paths=[]
    for ext in map(int,args.configs.split(',')):
        for run in range(1,args.repeats+1):
            path=out/f'dense{dense}_ext{ext}_run{run}.txt'
            print(f'RUN dense={dense} ext={ext} repeat={run}',flush=True)
            with path.open('w',encoding='utf-8') as log:
                subprocess.run([sys.executable,'-u','tools/deploy_app.py',args.app,
                    '--bit',args.bit,'--secs','18','--perf-config',f'{ext},{dense}'],
                    cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,check=True)
            rows,end,meta=read(path)
            if meta.get('ext')!=str(ext) or meta.get('dense')!=str(dense):
                raise RuntimeError(f'Wrong configuration: {path}: {meta}')
            if set(rows)!=set(range(240)) or not end or 'uf=0 err=0 ' not in end[0]:
                raise RuntimeError(f'Incomplete/error replay: {path}')
            if baseline is None: baseline=rows
            for f,v in baseline.items():
                if (v['hash'],v['scene_cmds'],v['frag'])!=(rows[f]['hash'],rows[f]['scene_cmds'],rows[f]['frag']):
                    raise RuntimeError(f'Scene/pixel mismatch at {path} frame {f}')
            if dense==0:
                for f,h in {119:'3d619b80',160:'2f62b6fa',220:'6d3ca4a1'}.items():
                    if rows[f]['hash']!=h: raise RuntimeError(f'Explosion golden mismatch {path} frame {f}')
            paths.append(str(path))
            with (out/f'dense{dense}_report.json').open('w',encoding='utf-8') as report:
                subprocess.run([sys.executable,'tools/analyze_perf.py',*paths,'--check'],
                    cwd=ROOT,stdout=report,check=True)
            print(f'PASS dense={dense} ext={ext} repeat={run}: {end[0]}',flush=True)
print('MATRIX PASS',flush=True)
