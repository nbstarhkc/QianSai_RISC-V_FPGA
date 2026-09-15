"""Summarize fixed-tick board replays; compare frame hashes and scene identity."""
import argparse
import json
import math
from pathlib import Path
import re
import statistics

def read(path):
    raw = Path(path).read_bytes()
    text = raw.decode('utf-16' if raw.startswith(b'\xff\xfe') else 'utf-8', errors='replace')
    rows = {}
    for m in re.findall(r'PERF (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) ([0-9a-f]+)', text):
        rows[int(m[0])] = dict(zip(['upd','build','submit','total','cmds','frag','hash'],
                                  [*map(int,m[1:7]),m[7]]))
    header=re.findall(r'PERF_BEGIN[^\r\n]*',text)[-1:]
    meta=dict(re.findall(r'(\w+)=(\d+)',header[0])) if header else {}
    for row in rows.values():
        row['scene_cmds']=row['cmds']+3*int(meta.get('bg3',0))
    return rows, re.findall(r'PERF_END[^\r\n]*',text)[-1:],meta

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('logs',nargs='+'); ap.add_argument('--out')
    ap.add_argument('--check',action='store_true',help='fail on incomplete replay, scene/hash mismatch or engine/scanout errors')
    a=ap.parse_args(); result={}; baseline=None; baseline_meta=None; failed=False
    for path in a.logs:
        rows,end,meta=read(path)
        r={'frames':len(rows),'end':end,'configuration':meta}
        if baseline is None: baseline=rows; baseline_meta=meta
        r['scene_identity_match']=all(meta.get(k,'0')==baseline_meta.get(k,'0') for k in ('stage','mode','dense'))
        r['scene_mismatches']=[i for i in rows if i in baseline and
           (rows[i]['scene_cmds'],rows[i]['frag']) != (baseline[i]['scene_cmds'],baseline[i]['frag'])]
        r['hashes']={i:v['hash'] for i,v in rows.items() if v['hash']!='0'}
        r['hash_mismatches']=[i for i,v in baseline.items() if v['hash']!='0' and
                              (i not in rows or rows[i]['hash']!=v['hash'])]
        r['counters']=dict((k,int(v)) for k,v in re.findall(r'(\w+)=(\d+)',end[0])) if end else {}
        r['valid_replay']=(set(rows)==set(range(240)) and
            set(r['hashes'])=={119,160,220} and bool(end) and
            'uf=0 err=0 ' in end[0] and r['counters'].get('ownership',0)==0 and
            (not (int(meta.get('ext',0))&2) or r['counters'].get('overlap',0)>0) and
            r['scene_identity_match'] and not r['scene_mismatches'] and not r['hash_mismatches'])
        failed |= not r['valid_replay']
        phases=[('dense_early',5,119),('dense_late',120,239)] if meta.get('dense')=='1' else [('before_explosion',5,119),('explosion',120,239)]
        for phase,lo,hi in phases:
            # Hash capture drains the renderer after the timed section. Exclude
            # the next iteration, whose usual CPU/GPU overlap is interrupted.
            sample=[v for i,v in rows.items() if lo<=i<=hi and i not in (120,161,221)]
            if not sample: continue
            t=sorted(v['total'] for v in sample)
            r[phase]={'n':len(t),'mean_us':round(statistics.mean(t),1),
                'p95_us':t[math.ceil(.95*len(t))-1], 'max_us':max(t),
                'throughput_fps':round(1e6/statistics.mean(t),2),
                'cpu_build_us':round(statistics.mean(v['build'] for v in sample),1)}
        result[path]=r
    report=json.dumps(result,ensure_ascii=False,indent=2)
    print(report)
    if a.out: Path(a.out).write_text(report,encoding='utf-8')
    if a.check and failed: raise SystemExit('Replay validation failed; do not accept its performance numbers')

if __name__=='__main__': main()
