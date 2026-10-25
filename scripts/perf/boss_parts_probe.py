"""Real Boss movement + production ordered affine geometry, offline parts budget."""
from pathlib import Path
import subprocess, json, re, sys
import numpy as np
from check_boss_project import PRE, function
ROOT=Path(__file__).resolve().parents[2]
RR=ROOT/'game_center/firmware/rrootage'
WORK=ROOT/'tmp/boss_parts_20261025';WORK.mkdir(exist_ok=True)
ZIG=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
def run(cmd):
 p=subprocess.run(list(map(str,cmd)),cwd=ROOT,capture_output=True,text=True)
 if p.returncode:raise RuntimeError(p.stdout+p.stderr)
 return p.stdout

def capture():
 draw=(RR/'draw2_sim.c').read_text(encoding='utf-8');frame=(RR/'frame_sim.c').read_text(encoding='utf-8')
 pre=PRE[PRE.index('#include <stdint.h>'):]
 pre=re.sub(r'#define (FIELD_SCREEN_RATIO|BOSS_PATTERN_CHANGE_CNT|CREATING|ATTACKING|CHANGE|LAST_ATTACK|DESTROIED) .*\n','',pre)
 start=pre.index('typedef struct {int32_t qx');end=pre.index('static int g_rr_skip_boss')
 pre=pre[:start]+pre[end:]
 pre=pre.replace('int ok=(++attempt%7)!=0;', 'int ok=1; ++attempt;')
 # Actual atlas dimensions, no fixture images.
 atlas=(RR/'atlas_table.h').read_text()
 entries=re.findall(r'\{"(line_unit|tri_unit)",(\d+)u,(\d+),(\d+),(\d+),(\d+),',atlas)
 print('atlas candidates',entries)
 # Names are selected identically to d2_cache_cells.
 for line in atlas.splitlines():
  if 'line_' in line or 'tri_' in line:print(line)
 funcs='\n'.join(function(draw,n) for n in ['w2s_ratio_q16','w2sx_q16','w2sy_q16','emit_seg_i','emit_line_fx','d2_line_q','d2_line_part_q','emit_tri_i','d2_square_q'])
 funcs=funcs.replace('for(i=0;i<2;i++)emit_tri_i', '{uint32_t*p=record(5);for(int k=0;k<4;k++){p[1+k*2]=vx[k];p[2+k*2]=vy[k];}} for(i=0;i<2;i++)emit_tri_i')
 wings='\n'.join(function(frame,n) for n in ['qmul16','draw_wing_engine','draw_ewing_engine','draw_boss_engine'])
 # Record stable per-edge groups before the original line, retain real ordered geometry.
 wings=wings.replace('d2_line_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240);','record(4)[1]=t*16+j; d2_line_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240);')
 wings=wings.replace('d2_line_q(lxq, lyq, lzq, exq, eyq, ezq, 220);','record(4)[1]=t*16+8+j; d2_line_q(lxq, lyq, lzq, exq, eyq, ezq, 220);')
 main=r'''
int main(void){
 _setmode(_fileno(stdout),_O_BINARY);
 fprintf(stderr,"init\\n");foe_pools_init();foe_init_tables();foe_init();frag_init();player_init(0);fprintf(stderr,"pools ready\\n");
 FILE*bf=fopen("tmp/boss_parts_20261025/barrage.bin","rb");static unsigned char blob[64756];fread(blob,1,sizeof(blob),bf);fclose(bf);
 for(int k=0;k<RR_BARRAGE_COUNT;k++)foe_load_barrage_mem(blob+g_rr_barrage[k].off,g_rr_barrage[k].len);
 boss_barrage_table_board();
 fprintf(stderr,"loaded\\n");mode=0;g_perf_mode=1;createBoss(191875,((int64_t)1260*281474976710656LL)/100,4);fprintf(stderr,"created\\n");
 for(int tick=0;tick<1000;tick++){
  moveBoss(); count=attempt=0;draw_boss_engine();
  uint32_t header[8]={tick,boss.state,boss.x,boss.y,count,boss.patternIdx,boss.r,boss.g};
  fwrite(header,4,8,stdout);fwrite(seq,80,count,stdout);
 }
 return 0;
}
'''
 # PERF disables actual foe battery in normal frame only; keep production moveBoss and stub allocation by real foe module.
 text='#include <io.h>\n#include <fcntl.h>\n#define BOSS_SIM_NO_MAIN\nint g_perf_mode;\n#include "boss_sim.c"\n'+pre+funcs+wings+main
 (WORK/'host.h').write_text('#define RR_BOARD_H\n#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n#define RR_TRACE(...) fprintf(stderr,__VA_ARGS__)\n#define rr_printf(...) fprintf(stderr,__VA_ARGS__)\n#define rr_fprintf fprintf\nextern int g_perf_mode;\nuint32_t blit2_hal_tick(void);\nvoid* rr_arena_alloc(uint32_t,uint32_t);\n')
 text+='\nvoid* rr_arena_alloc(uint32_t n,uint32_t a){return calloc(1,n);}\nuint32_t blit2_hal_tick(void){return 0;}\nvoid gc_rumble(unsigned a,unsigned b,unsigned c){}\nvoid d2_shot_q(int32_t a,int32_t b,int32_t c,int d,int32_t e){}\n'
 text=text.replace('D2Cell lc={4096,3,40,1,20},tc={8192,40,40,0,0}', 'D2Cell lc={104960,3,40,2,19},tc={106880,40,40,1,38}')
 (WORK/'capture.c').write_text(text,encoding='utf-8')
 import zlib
 (WORK/'barrage.bin').write_bytes(zlib.decompress((ROOT/'game_center/assets/build/rr_barrage_z.bin').read_bytes(),-15))
 cmd=[ZIG,'cc','-O2','-fwrapv','-DRR_BOARD','-DRR_HOST_TEST','-include',WORK/'host.h','-ffunction-sections','-fdata-sections','-I',RR,WORK/'capture.c']
 cmd += [RR/(n+'.c') for n in ['foe_sim','bml_vm','player_sim','shot_sim','frag_sim']]
 cmd += ['-Wl,--gc-sections','-o',WORK/'capture.exe']
 run(cmd)
 with (WORK/'capture.bin').open('wb') as out:
  subprocess.run([str(WORK/'capture.exe')],stdout=out,check=True,cwd=ROOT)
def analyze():
 import struct,hashlib
 raw=(WORK/'capture.bin').read_bytes();pos=0;frames=[];quads=[]
 while pos<len(raw):
  hdr=struct.unpack_from('<8I',raw,pos);pos+=32
  seq=np.frombuffer(raw,dtype='<u4',count=hdr[4]*20,offset=pos).reshape(-1,20).copy();pos+=hdr[4]*80
  group=-1;groups={};wing=[];quad=None
  for d in seq:
   if d[0]==4:group=int(d[1]);groups.setdefault(group,[])
   elif d[0]==5:
    quad=d[1:9].view(np.int32).reshape(4,2).astype(float)/65536;quads.append(quad);wing.append([quad,[]])
   elif d[0]==1:
    if group>=0:groups[group].append(d)
    if wing and int(d[1])==106880:wing[-1][1].append(d)
  if hdr[1] not in (1,3):continue
  ds=seq[seq[:,0]==1];base=sum(int(d[3])*int(d[4]) for d in ds)
  edge_area=0;edge_count=0;edge_big=0
  for group,items in groups.items():
   if not items:continue
   x=[((int(d[2])-0x100000)%2560)//4 for d in items];y=[(int(d[2])-0x100000)//2560 for d in items]
   w=max(a+int(d[3]) for a,d in zip(x,items))-min(x);h=max(a+int(d[4]) for a,d in zip(y,items))-min(y)
   edge_area+=w*h;edge_count+=1;edge_big+=w>64 or h>64
  wing_area=0;wing_orig=0;wing_count=0;wing_big=0
  errors=[]
  for quad,items in wing:
   if len(items)!=2:continue
   lo=np.floor(quad.min(axis=0));hi=np.ceil(quad.max(axis=0));wh=hi-lo+2
   wing_area+=int(np.prod(wh));wing_orig+=sum(int(d[3])*int(d[4]) for d in items);wing_count+=1;wing_big+=bool((wh>64).any())
   errors.append(float(np.linalg.norm(quad[3]-(quad[0]+quad[2]-quad[1]))))
  frames.append(dict(tick=hdr[0],wing_descriptors=[[d.tolist() for d in items] for q,items in wing if len(items)==2],quads=[q.tolist() for q,items in wing if len(items)==2],x=hdr[2],y=hdr[3],commands=len(ds),bbox=base,edge_commands=edge_count,edge_bbox=edge_area,edge_oversize=edge_big,wing_commands=wing_count,wing_bbox=wing_area,wing_original_bbox=wing_orig,wing_oversize=wing_big,parallelogram_errors=errors))
 summary={'frames':len(frames),'capture_sha256':hashlib.sha256(raw).hexdigest(),'note':'640x480 game coordinates; pre-adapter budgets; stars/core markers excluded. Actual Boss create/move, normal stage18 seed191875; no firing/foe motion required for geometry.'}
 for key in ['commands','bbox','edge_commands','edge_bbox','edge_oversize','wing_commands','wing_bbox','wing_original_bbox','wing_oversize']:
  vals=[f[key] for f in frames];summary[key]={'min':min(vals),'median':float(np.median(vals)),'max':max(vals)}
 errs=[e for f in frames for e in f['parallelogram_errors']];summary['naive_affine_fourth_corner_error_px']={'p50':float(np.median(errs)),'p95':float(np.percentile(errs,95)),'max':max(errs)}
 summary['wing_shape_motion']={}
 qs=np.array([f['quads'] for f in frames]);q0=qs[0];res=[]
 for q in qs:
  errs=[]
  for old,new in zip(q0,q):
   mat=np.stack([old[1]-old[0],old[2]-old[0]],axis=1)
   uv=np.linalg.solve(mat,old[3]-old[0]);predict=new[0]+np.stack([new[1]-new[0],new[2]-new[0]],axis=1)@uv
   errs.append(np.linalg.norm(predict-new[3]))
  res.extend(errs)
 summary['wing_shape_motion']={'affine_reference_fourth_corner_residual_p95_px':float(np.percentile(res,95)),'max_px':float(max(res))}
 # An optimistic per-wing bank: exact first triangle and fourth-point residual only.
 # Greedy <=1 physical-pixel covering, no raster approximation hidden in this count.
 banks=[];allerr=[];res_by_wing=[]
 for wi in range(qs.shape[1]):
  uv=[];basis=[]
  for q in qs[:,wi]:
   m=np.stack([q[1]-q[0],q[2]-q[0]],axis=1);basis.append(m)
   uv.append(np.linalg.solve(m,q[3]-q[0]))
  uv=np.array(uv);basis=np.array(basis);res_by_wing.append(float(max(np.linalg.norm(np.einsum('nij,nj->ni',basis,uv-uv[0]),axis=1)*0.75)));selected=[];best=np.full(len(uv),np.inf)
  for step in range(64):
   j=int(np.argmax(best));selected.append(j)
   err=np.linalg.norm(np.einsum('nij,nj->ni',basis,uv-uv[j]),axis=1)*0.75
   best=np.minimum(best,err)
   if best.max()<=1:break
  banks.append(len(selected));allerr.extend(best.tolist())
 # Low-dimensional shared bank: classify the fourth vertex in an affine
 # basis of the first triangle. This is the sparse reusable one-side route,
 # not a whole-Boss or per-edge bitmap.
 uvall=[];bases=[]
 for q in qs.reshape(-1,4,2):
  m=np.stack([q[1]-q[0],q[2]-q[0]],axis=1)
  uvall.append(np.linalg.solve(m,q[3]-q[0]));bases.append(m)
 uvall=np.array(uvall);bases=np.array(bases)
 shared=[]
 for quantum in [0.25,0.125,0.0625,0.03125]:
  quant=np.round(uvall/quantum)*quantum
  err=np.linalg.norm(np.einsum('nij,nj->ni',bases,quant-uvall),axis=1)*0.75
  templates=len(np.unique(quant,axis=0))
  shared.append({'quantum':quantum,'templates':templates,'p95_corner_error_physical_px':float(np.percentile(err,95)),'max_corner_error_physical_px':float(max(err)),'bytes_at_32square':templates*4096})
 summary['selective_single_pose']={'eligible_wings_one_px':sum(v<=1 for v in res_by_wing),'per_wing_max_fourth_corner_physical_error':res_by_wing,'note':'only 4th-corner shape, texture resolution/mapped pixel comparison not yet evaluated'}
 # Tight source aspect budget in the first-triangle basis, including 1px pad.
 sparse=[]
 for wi,v in enumerate(res_by_wing):
  if v>1:continue
  q=qs[0,wi];m=np.stack([q[1]-q[0],q[2]-q[0]],axis=1)
  coords=np.linalg.solve(m,(q-q[0]).T).T;lo=coords.min(axis=0);hi=coords.max(axis=0)
  extent=(hi-lo)*np.linalg.norm(m,axis=0)*0.75
  sparse.append({'wing':wi,'source_w_at_native':int(np.ceil(extent[0]))+2,'source_h_at_native':int(np.ceil(extent[1]))+2,'reference_uv':coords.tolist(),'fourth_corner_error_max':v})
 summary['selective_single_pose']['native_source_bounds']=sparse
 summary['selective_single_pose']['native_source_bytes']=sum(s['source_w_at_native']*s['source_h_at_native']*4 for s in sparse)
 summary['selective_single_pose']['native_source_exceeds_64']=sum(s['source_w_at_native']>64 or s['source_h_at_native']>64 for s in sparse)
 summary['selective_single_pose']['warning']='first-triangle basis may be near-singular; these bounds expose the anisotropy rather than using 32square as native quality'
 summary['shared_single_side_bank']=shared
 summary['wing_shape_motion']['optimistic_one_physical_pixel_pose_bank']={'poses_total':sum(banks),'poses_per_wing_max':max(banks),'poses_per_wing_median':float(np.median(banks)),'32square_bytes':sum(banks)*32*32*4,'24square_bytes':sum(banks)*24*24*4,'max_corner_error_after_cover':max(allerr),'limit_each':64,'note':'first triangle exact; fourth corner only, ignores texel/raster and clipping error; 1px is not visual approval'}
 assert max(res)>10,'negative budget fixture lost motion diversity'
 assert len(set((f['x'],f['y']) for f in frames))>100,'Boss frozen'
 # Deliberately frozen affine reference must fail the one-pixel shape gate.
 assert np.percentile(res,95)*0.75>1,'negative control escaped'
 summary['negative_controls']={'frozen_reference_rejected':True,'movement_positions':len(set((f['x'],f['y']) for f in frames))}
 for size in [24,32,48,64]:
  summary['wing_shape_motion'][str(size)]={'source_bytes_all_cold':68*size*size*4,'single_source_bytes':size*size*4,'source_reloads_assuming_8small_1large':68,'note':'per-wing distinct shape; reuse cannot be assumed across 68 textures'}
 (WORK/'budget.json').write_text(json.dumps({'summary':summary,'frames':frames},indent=2));print(json.dumps(summary,indent=2))

if __name__=='__main__':
 if '--analyze' not in sys.argv:capture()
 analyze()
