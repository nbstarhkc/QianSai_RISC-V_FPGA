"""Compare every complete scene framebuffer AND its actual RGB scan signature."""
import json
import re
from pathlib import Path
import subprocess
import sys
from analyze_perf import read

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'logs/perf_20260915/scene_audits'
OUT.mkdir(exist_ok=True)
results=[]
for dense in (0,1):
    reference=None
    for ext in (0,7):
        path=OUT/f'dense{dense}_ext{ext}.txt'
        print(f'SCENE AUDIT dense={dense} ext={ext}',flush=True)
        with path.open('w',encoding='utf-8') as log:
            subprocess.run([sys.executable,'-u','tools/deploy_app.py','firmware/build/scene_audit_v2.bin',
                '--bit','logs/perf_20260915/final.bit','--secs','50','--perf-config',f'{ext},{dense}'],
                cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,check=True)
        rows,end,meta=read(path)
        text=path.read_text(encoding='utf-8')
        scans={int(f):(int(base,16),int(mem,16),int(scan,16),int(uf)) for f,base,mem,scan,uf in
            re.findall(r'PERF_SCAN (\d+) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) (\d+)',text)}
        if 'PERF_SCAN_ERROR' in text or set(rows)!=set(range(240)) or set(scans)!=set(range(240)):
            raise RuntimeError(f'Incomplete/failed audit {path}')
        if not end or 'uf=0 err=0 ' not in end[0] or 'ownership=0' not in end[0]:
            raise RuntimeError(f'Hardware status error {path}')
        if reference is None: reference=rows
        for f,v in rows.items():
            base,mem,scan,uf=scans[f]
            if mem!=scan or mem!=int(v['hash'],16) or uf!=0 or v['hash']!=reference[f]['hash']:
                raise RuntimeError(f'Pixel mismatch {path} frame {f}')
            if (v['scene_cmds'],v['frag'])!=(reference[f]['scene_cmds'],reference[f]['frag']):
                raise RuntimeError(f'Scene mismatch {path} frame {f}')
        result={'path':str(path),'frames':len(rows),'scan_frames':len(scans),'configuration':meta,
                'buffers':sorted({v[0] for v in scans.values()}),'pixel_mismatches':0,'underflows':0,
                'ownership_errors':0}
        results.append(result)
        (OUT/'results.json').write_text(json.dumps(results,indent=2),encoding='utf-8')
        print(f'PASS: {path.name}: 240 memory + scan frames, all buffers',flush=True)
print('SCENE AUDITS PASS',flush=True)
