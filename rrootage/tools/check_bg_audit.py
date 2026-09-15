"""Compare every audited board background against an independent integer raster reference."""
import argparse
import json
from pathlib import Path
import numpy as np

def check(path):
    raw=Path(path).read_bytes()
    text=raw.decode('utf-16' if raw.startswith(b'\xff\xfe') else 'utf-8',errors='replace')
    rows={}
    for line in text.splitlines():
        if line.startswith('BG '):
            v=line.split()[1:]
            if len(v)==25: rows[int(v[0])]=v
    x=np.arange(320,dtype=np.int64)[None,:]
    y=np.arange(480,dtype=np.int64)[:,None]
    bad=[]; hashes=[]; scans={}
    for line in text.splitlines():
        if line.startswith('BG_SCAN '):
            v=line.split()[1:]
            if len(v)==5: scans[int(v[0])]=v
    for f,v in sorted(rows.items()):
        out=np.full((480,640),0xff05070d,dtype=np.uint32)
        field=out[:,160:480]
        for p in range(3):
            a,b,c,d,u,vv,color=[int(z,16) for z in v[4+7*p:11+7*p]]
            a,b,c,d,u,vv=[z-(1<<32) if z&(1<<31) else z for z in (a,b,c,d,u,vv)]
            sx=((u+a*x+b*y)>>16)&63
            sy=((vv+c*x+d*y)>>16)&31
            if color!=0xff05070d: field[(sx==0)|(sy==0)]=color
        h=2166136261
        for word in out.ravel().tolist(): h=((h^word)*16777619)&0xffffffff
        hashes.append('%08x'%h)
        if h!=int(v[2],16): bad.append({'frame':f,'board':v[2],'expected':'%08x'%h})
        if f in scans and h!=int(scans[f][3],16):
            bad.append({'frame':f,'scan':scans[f][3],'expected':'%08x'%h})
    result={'path':str(path),'frames':len(rows),'mismatches':bad,
            'buffers':sorted({int(v[1]) for v in rows.values()}),
            'underflows':sorted({int(v[3]) for v in rows.values()}),
            'unique_frames':len(set(hashes)),'completed':'BG_END' in text}
    result['scan_frames']=len(scans)
    result['scan_underflows']=sorted({int(v[4]) for v in scans.values()})
    print(json.dumps(result,indent=2))
    if set(rows)!=set(range(120)) or bad or not result['completed'] or (scans and len(scans)!=120):
        raise SystemExit('Background audit FAILED')
    return result

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('log'); ap.add_argument('--out')
    a=ap.parse_args(); result=check(a.log)
    if a.out: Path(a.out).write_text(json.dumps(result,indent=2),encoding='utf-8')
