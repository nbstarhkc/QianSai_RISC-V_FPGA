"""Fixed-scene render A/B, with raw UART and transition filtering.
L = 256 enemies + twelve lightning bolts. B = fixed 384 enemies.
I = 256 enemies + 512 XP drops, including screen-edge clipping.
E toggles exact lightning strips; Y toggles two/four row blocks; K toggles XP caching.
[ toggles private on-chip world composition; Z toggles background row pipelining.
- toggles read pipelining; / toggles write pipelining.
"""
import argparse,json,re,time
from pathlib import Path

def records(raw):
 out=[]
 for block in raw.decode('ascii',errors='replace').split('HW fps=')[1:]:
  r={k:int(v,16) for k,v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})','fps='+block)}
  if 'cpu' in r and 'sc_delta' in r:out.append(r)
 return out

def main():
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--scene',choices=['B','L','I'],default='L')
 ap.add_argument('--toggle',choices=['E','Y','K','Z','[','-','/'],default='E')
 ap.add_argument('--seconds',type=float,default=20)
 ap.add_argument('--out',type=Path,required=True)
 ap.add_argument('--analyze-only',action='store_true',help='analyze the existing --out UART log')
 args=ap.parse_args();raw=bytearray()
 if args.analyze_only:
  raw=args.out.read_bytes()
 else:
  import serial
  with serial.Serial('COM22',230400,timeout=.2) as port:
   port.reset_input_buffer();port.write(args.scene.encode())
   for segment in range(3):
    if segment:port.write(args.toggle.encode())
    start=time.monotonic()
    while time.monotonic()-start<args.seconds:raw.extend(port.read(4096))
  args.out.write_bytes(raw)
 samples=records(raw);groups={}
 key={'E':'bolt_slice','Y':'row_pipe','K':'gem_cache','Z':'bg_pipe','[':'tile','-':'rdp2','/':'wrp2'}[args.toggle]
 if any(r.get('underflow') or r.get('axi_errors') for r in samples):raise RuntimeError('Video/AXI error')
 for prev,r in zip(samples,samples[1:]):
  if r.get('underflow') or r.get('axi_errors'):raise RuntimeError('Video/AXI error')
  if args.toggle=='[' and r.get('tile_fallbacks'):raise RuntimeError('Tile capacity fallback in fixed-scene comparison')
  if r.get(key)!=prev.get(key) or r.get('game_frame')!=10000 or r.get('enemies')!=(384 if args.scene=='B' else 256):continue
  if args.scene=='I' and r.get('drops')!=512:continue
  groups.setdefault(r[key],[]).append(r)
 result={'scene':args.scene,'toggle':args.toggle,'log':str(args.out),'groups':{}}
 for mode,rows in groups.items():
  if len(rows)<4:raise RuntimeError('Too few stable records')
  result['groups'][str(mode)]={'reports':len(rows),'fps':3600*len(rows)/sum(r['sc_delta'] for r in rows),
   **{k:sum(r[k] for r in rows)/len(rows) for k in ['eng','sim_ticks','world_ticks','hud_ticks','peak','trail_ticks','p0b','p03','p08','p0a','p12','p0c','p18','p17','p1c','p11','p10','p02','p0d']},
   **{k:sum(r[k] for r in rows)/len(rows) for k in ['tile_build','tile_play','tile_cmds','tile_refs','cpf','wsort','wshad','wbody'] if all(k in r for r in rows)},
   **{k+'_percent':100*sum(r[k] for r in rows)/sum(r['perf_ticks'] for r in rows) for k in ['p00','p05','p15'] if all(k in r and r.get('perf_ticks') for r in rows)}}
 if len(groups)!=2:raise RuntimeError('Missing comparison mode')
 result['fps_gain_percent']=(result['groups']['1']['fps']/result['groups']['0']['fps']-1)*100
 args.out.with_suffix('.json').write_text(json.dumps(result,indent=2)+'\n')
 print(json.dumps(result,indent=2))
if __name__=='__main__':main()
