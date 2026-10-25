"""Compile actual candidate C integer matrix replay, rasterize against actual captured old descriptors."""
from pathlib import Path
import subprocess,json,numpy as np
from check_boss_project import PRE,function,generated
import build_boss_parts as bake
ROOT=bake.ROOT;W=bake.W;RR=bake.RR
ZIG=Path.home()/'tool/zig-windows-x86_64-0.13.0/zig.exe'
def main():
 src=(W/'rejected_source/game_center/firmware/rrootage/draw2_sim.c').read_text(encoding='utf-8');gen=(W/'rejected_source/stream/firmware/draw2_sim_soa.c').read_text(encoding='utf-8')
 fn=function(src.replace('static int bp_draw','static int32_t bp_draw'),'bp_draw');assert fn==function(gen.replace('static int bp_draw','static int32_t bp_draw'),'bp_draw')
 header='#include <io.h>\n#include <fcntl.h>\n#include "boss_parts_resource.h"\n#define BP_BASE 0x00600000u\nstatic int bp_ready=1;static unsigned g_boss_parts_hits;\n'
 main='''int main(int argc,char**argv){_setmode(_fileno(stdout),_O_BINARY);FILE*f=fopen(argv[1],"rb");int32_t data[9];while(fread(data,4,9,f)==9){count=0;int32_t x[4],y[4];for(int i=0;i<4;i++){x[i]=data[1+i*2];y[i]=data[2+i*2];}bp_draw(x,y,data[0]);fwrite(&count,4,1,stdout);fwrite(seq,80,count,stdout);}return 0;}'''
 inp=[];keys=[]
 for fi in range(0,len(bake.frames),15):
  for s in bake.selected:
   wi=s['wing'];keys.append((fi,wi));inp.append([wi,*np.round(bake.qs[fi,wi].flatten()*65536).astype(int)])
 (W/'replay_input.bin').write_bytes(np.array(inp,dtype='<i4').tobytes())
 def run(text,label):
  c=W/(label+'.c');exe=W/(label+'.exe');c.write_text(PRE+header+text+main)
  p=subprocess.run([str(ZIG),'cc','-O2','-fwrapv','-I',str(W/'rejected_source'),str(c),'-o',str(exe)],capture_output=True,text=True);assert p.returncode==0,p.stderr
  out=subprocess.run([str(exe),str(W/'replay_input.bin')],check=True,capture_output=True).stdout
  pos=0;ds=[]
  while pos<len(out):
   n=int(np.frombuffer(out,'<u4',1,pos)[0]);pos+=4;assert n==1,n
   ds.append(np.frombuffer(out,'<u4',20,pos).tolist());pos+=80
  assert len(ds)==len(keys);return ds
 good=run(fn,'replay_good');bad=run(fn.replace('int32_t v=(int32_t)', 'u+=262144;int32_t v=(int32_t)'),'replay_wrong')
 assert good!=bad
 resource=np.frombuffer((W/'parts.raw').read_bytes(),'<u4');y,x=np.mgrid[:180,:480]
 def raster(ds):
  out=np.zeros(x.shape+(3,),np.int64)
  for d in ds:
   dx=((int(d[2])-0x100000)%2560)//4;dy=(int(d[2])-0x100000)//2560;mx=(dx*3+3)//4;my=(dy*3+3)//4;mw=((dx+d[3])*3+3)//4-mx;mh=((dy+d[4])*3+3)//4-my
   ia,ib,ic,id,u,v=[int(np.array(z,dtype=np.uint32).view(np.int32)) for z in d[6:12]]
   u+=int((ia*(mx*4-dx*3)+ib*(my*4-dy*3))/3);v+=int((ic*(mx*4-dx*3)+id*(my*4-dy*3))/3)
   uu=(u+int(ia*4/3)*(x-mx)+int(ib*4/3)*(y-my))//65536;vv=(v+int(ic*4/3)*(x-mx)+int(id*4/3)*(y-my))//65536;tw,th=d[12:14]
   ok=(uu>=0)&(uu<tw)&(vv>=0)&(vv<th)&(x>=mx)&(x<mx+mw)&(y>=my)&(y<my+mh)
   pix=np.zeros(x.shape,np.uint32);pix[ok]=resource[(int(d[1])-0x600000)//4+vv[ok].astype(int)*tw+uu[ok].astype(int)]
   for ci,sh in enumerate([16,8,0]):out[...,ci]+=(pix>>sh)&255
  return np.minimum(out,255)
 errors=[];negative=[];changed=[];area=[]
 for idx,fi in enumerate(range(0,len(bake.frames),15)):
  old=sum((bake.mapped_sample(bake.frames[fi]['wing_descriptors'][s['wing']],x,y) for s in bake.selected));old=np.minimum(old,255)
  ds=good[idx*27:(idx+1)*27];cand=raster(ds);wrong=raster(bad[idx*27:(idx+1)*27]);delta=np.abs(old-cand)
  errors.append(float(delta.mean()));negative.append(float(np.abs(old-wrong).mean()));changed.append(float(np.any(delta,axis=-1).mean()));area.append(sum(d[3]*d[4] for d in ds))
  if idx in (0,30,60):bake.Image.fromarray(np.concatenate([old,cand,np.minimum(delta*6,255)],1).astype('uint8')).save(W/('parts_integer_compare_%d.png'%fi))
 assert np.mean(negative)>np.mean(errors)*1.1
 result={'source_generated_function_identical':True,'frames':len(errors),'commands_per_selected_wing':1,'old_commands_per_selected_wing':2,'integer_replay_bbox_median':float(np.median(area)),'integer_replay_mae_mean':float(np.mean(errors)),'integer_replay_mae_max':max(errors),'changed_fraction_mean':float(np.mean(changed)),'wrong_matrix_mae':float(np.mean(negative)),'negative_rejected':True,'limitation':'selected parts black background, not whole scene/HDMI; approximate not bit-identical'}
 (W/'integer_pixels.json').write_text(json.dumps(result,indent=2));print(json.dumps(result,indent=2))
if __name__=='__main__':main()
