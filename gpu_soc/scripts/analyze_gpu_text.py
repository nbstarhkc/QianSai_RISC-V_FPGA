"""Compare GPU/CPU text in one fixed scene: dev.py --keys '0:B,24:H,48:H' --observe 72."""
import argparse,json,re,statistics
from pathlib import Path
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('log',type=Path);ap.add_argument('--out',type=Path,required=True)
a=ap.parse_args();groups={0:[],1:[]};previous=None;excluded=0
for block in a.log.read_text(encoding='utf8').split('HW fps=')[1:]:
 s={k:int(v,16) for k,v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})','fps='+block)}
 if 'cpu' not in s or 'gpu_text' not in s:continue
 if s.get('underflow') or s.get('axi_errors'):raise SystemExit('Video/AXI error')
 mode=s['gpu_text']
 if previous!=mode:previous=mode;excluded+=1;continue
 if s.get('enemies')!=384 or s.get('game_frame')!=10000 or s.get('affine_uncached') or s.get('triple_buffer')!=1:raise SystemExit('Scene mismatch')
 groups[mode].append(s)
result={'log':str(a.log),'excluded_transition_reports':excluded,'groups':{}}
for mode,samples in groups.items():
 if len(samples)<4:raise SystemExit('Too few stable reports')
 r={'reports':len(samples),'fps':3600*len(samples)/sum(s['sc_delta'] for s in samples)}
 for k in ('eng','peak','world_ticks','hud_ticks','wait_ticks'):r[k]=statistics.mean(s[k] for s in samples)
 result['groups']['gpu' if mode else 'cpu']=r
result['fps_gain_percent']=100*(result['groups']['gpu']['fps']/result['groups']['cpu']['fps']-1)
a.out.write_text(json.dumps(result,indent=2)+'\n',encoding='utf8');print(json.dumps(result,indent=2))
