"""Compare cache bypass with caching on exactly the frozen B diagnostic scene."""
import argparse,json,re,statistics
from pathlib import Path
ap=argparse.ArgumentParser();ap.add_argument('log',type=Path);ap.add_argument('--out',type=Path);a=ap.parse_args()
records=[];previous=None;excluded=0
for block in re.split(r'HW fps=',a.log.read_text(errors='replace'))[1:]:
 if not re.match(r'[0-9a-f]{8}',block):continue
 fields={k:int(v,16) for k,v in re.findall(r'^\s*([a-z_]+)=([0-9a-f]{8})',block,re.M)}
 fields['fps']=int(block[:8],16)
 frozen=fields.get('game_frame')==10000 and fields.get('enemies')==384 and fields.get('nen')==384 and fields.get('ncp')==0
 mode=fields.get('affine_uncached') if frozen else None
 # Each engine average covers the preceding 60 rendered frames. The first
 # report after B/U may contain both modes, even if its final state is frozen.
 if frozen:
  if mode==previous:records.append(fields)
  else:excluded+=1
 previous=mode
result={'scene':'B: frozen game_frame=10000, same 384 enemies; new effects enabled in both modes','excluded_transition_reports':excluded,'samples':records,'groups':{}}
for mode in (0,1):
 rows=[r for r in records if r['affine_uncached']==mode]
 if not rows:continue
 result['groups']['cache' if mode==0 else 'reload_each_command']={'samples':len(rows),'fps_from_vsync':3600*len(rows)/sum(r['sc_delta'] for r in rows),'mean_work_peak':statistics.mean(r['peak'] for r in rows),'mean_engine_cycles':statistics.mean(r['eng'] for r in rows),'underflow_max':max(r['underflow'] for r in rows),'axi_errors_max':max(r['axi_errors'] for r in rows)}
if a.out:a.out.write_text(json.dumps(result,indent=2)+'\n')
print(json.dumps(result['groups'],indent=2))
