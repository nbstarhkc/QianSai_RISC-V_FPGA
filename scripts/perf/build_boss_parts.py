"""One bounded 27-wing PERF candidate: actual atlas, two production triangles -> tight affine source.
Uses existing capture, never regenerates movement. Outputs a generated C resource and offline pixels.
"""
from pathlib import Path
import json,zlib,numpy as np,hashlib
from PIL import Image
ROOT=Path(__file__).resolve().parents[2]; RR=ROOT/'game_center/firmware/rrootage'; W=ROOT/'tmp/boss_parts_20261025'
D=json.load(open(W/'budget.json'));frames=D['frames'];qs=np.array([f['quads'] for f in frames]);
selected=[s for s in D['summary']['selective_single_pose']['native_source_bounds'] if s['source_w_at_native']<=64 and s['source_h_at_native']<=64]
atlas=np.frombuffer(zlib.decompress((ROOT/'game_center/assets/build/rr_atlas_z.bin').read_bytes(),-15),'<u4')

def sample(ds,x,y):
 out=np.zeros(x.shape+(3,),np.int64)
 for d in ds:
  dx=((int(d[2])-0x100000)%2560)//4;dy=(int(d[2])-0x100000)//2560
  ia,ib,ic,id,u,v=[int(np.array(z,dtype=np.uint32).view(np.int32)) for z in d[6:12]]
  uu=np.floor((u+ia*(x-dx)+ib*(y-dy))/65536).astype(int);vv=np.floor((v+ic*(x-dx)+id*(y-dy))/65536).astype(int)
  ok=(uu>=0)&(uu<40)&(vv>=0)&(vv<40)&(x>=dx)&(x<dx+d[3])&(y>=dy)&(y<dy+d[4])
  pix=np.zeros(x.shape,np.uint32);pix[ok]=atlas[int(d[1])//4+vv[ok]*40+uu[ok]]
  a=(pix>>24)*64//255
  for c,shift in enumerate([16,8,0]):out[...,c]+=((pix>>shift)&255)*a//255
 return np.minimum(out,255)

def mapped_sample(ds,x,y):
 # Exact existing adapter rational step incl signed division truncation.
 out=np.zeros(x.shape+(3,),np.int64)
 for d in ds:
  dx=((int(d[2])-0x100000)%2560)//4;dy=(int(d[2])-0x100000)//2560
  mx=(dx*3+3)//4;my=(dy*3+3)//4;mw=((dx+d[3])*3+3)//4-mx;mh=((dy+d[4])*3+3)//4-my
  ia,ib,ic,id,u,v=[int(np.array(z,dtype=np.uint32).view(np.int32)) for z in d[6:12]]
  u+=int((ia*(mx*4-dx*3)+ib*(my*4-dy*3))/3);v+=int((ic*(mx*4-dx*3)+id*(my*4-dy*3))/3)
  uu=(u+int(ia*4/3)*(x-mx)+int(ib*4/3)*(y-my))//65536;vv=(v+int(ic*4/3)*(x-mx)+int(id*4/3)*(y-my))//65536
  ok=(uu>=0)&(uu<40)&(vv>=0)&(vv<40)&(x>=mx)&(x<mx+mw)&(y>=my)&(y<my+mh)
  pix=np.zeros(x.shape,np.uint32);pix[ok]=atlas[int(d[1])//4+vv[ok].astype(int)*40+uu[ok].astype(int)]
  a=(pix>>24)*64//255
  for c,shift in enumerate([16,8,0]):out[...,c]+=((pix>>shift)&255)*a//255
 return np.minimum(out,255)

def main():
 allraw=bytearray();meta=[];textures={};totalarea=[]
 for s in selected:
  wi=s['wing'];q=qs[0,wi];mat=np.stack([q[1]-q[0],q[2]-q[0]],axis=1);uv=np.linalg.solve(mat,(q-q[0]).T).T
  w=s['source_w_at_native'];h=s['source_h_at_native'];lo=uv.min(0);hi=uv.max(0)
  density=np.array([w-2,h-2])/(hi-lo);lo=lo-1/density
  yy,xx=np.mgrid[:h,:w];coords=np.stack([lo[0]+xx/density[0],lo[1]+yy/density[1]],axis=-1)
  points=np.einsum('ij,hwj->hwi',mat,coords)+np.round(q[0])
  rgb=sample(frames[0]['wing_descriptors'][wi],points[...,0],points[...,1])
  rgba=(np.where(rgb.any(-1),255,0).astype(np.uint32)<<24)|(rgb[...,0].astype(np.uint32)<<16)|(rgb[...,1].astype(np.uint32)<<8)|rgb[...,2].astype(np.uint32)
  textures[wi]=(rgba,density,lo)
  meta.append([wi,len(allraw),w,h,*np.round(density*65536).astype(int),*np.round(lo*65536).astype(int)])
  allraw+=rgba.astype('<u4').tobytes()
 packed=zlib.compressobj(9,zlib.DEFLATED,-15,strategy=zlib.Z_FIXED);packed=packed.compress(allraw)+packed.flush()
 # Raster continuous poses at physical resolution, production old affine vs source replay.
 y,x=np.mgrid[:180,:480];errors=[];changed=[];energies=[];negative=[];areas=[]
 for fi in range(0,len(frames),15):
  f=frames[fi];old=np.zeros(x.shape+(3,),np.int64);new=old.copy();wrong=old.copy();area=0
  for wi,(rgba,density,lo) in textures.items():
   q=qs[fi,wi];mat=np.stack([q[1]-q[0],q[2]-q[0]],axis=1);inv=np.linalg.inv(mat);origin=np.round(q[0]);w=rgba.shape[1];h=rgba.shape[0]
   old+=mapped_sample(f['wing_descriptors'][wi],x,y)
   uv=np.einsum('ij,hwj->hwi',inv,np.stack([x*4/3-origin[0],y*4/3-origin[1]],-1));coords=(uv-lo)*density
   for dest,offset in [(new,0),(wrong,4)]:
    u=np.floor(coords[...,0]+offset).astype(int);v=np.floor(coords[...,1]).astype(int);ok=(u>=0)&(u<w)&(v>=0)&(v<h)
    pix=np.zeros(x.shape,np.uint32);pix[ok]=rgba[v[ok],u[ok]]
    for c,sh in enumerate([16,8,0]):dest[...,c]+=(pix>>sh)&255
   corners=np.array([[0,0],[w,0],[0,h],[w,h]])/density+lo
   bounds=np.einsum('ij,kj->ki',mat,corners)+origin
   wh=np.ceil(bounds.max(0))-np.floor(bounds.min(0))+2;area+=int(np.prod(wh))
  old=np.minimum(old,255);new=np.minimum(new,255);wrong=np.minimum(wrong,255);delta=np.abs(old-new)
  errors.append(float(delta.mean()));changed.append(float(np.any(delta,axis=-1).mean()));energies.append(float(old.mean()));negative.append(float(np.abs(old-wrong).mean()));areas.append(area)
  if fi in (0,450,900):
   Image.fromarray(np.concatenate([old,new,np.minimum(delta*6,255)],axis=1).astype('uint8')).save(W/('parts_compare_%d.png'%fi))
 assert np.mean(negative)>np.mean(errors)*1.1,'wrong matrix negative control did not increase error'
 summary=dict(raw_bytes=len(allraw),compressed_bytes=len(packed),selected=[x[0] for x in meta],selected_original_bbox_median=float(np.median([sum(int(a[3])*int(a[4]) for wi in textures for a in f['wing_descriptors'][wi]) for f in frames])),candidate_bbox_median=float(np.median(areas)),sampled_frames=len(errors),mae_physical_rgb_mean=float(np.mean(errors)),mae_physical_rgb_max=float(max(errors)),changed_fraction_mean=float(np.mean(changed)),old_energy_mean=float(np.mean(energies)),wrong_matrix_mae_mean=float(np.mean(negative)),note='selected wings only on black; exact old mapped integer matrices, candidate floating reference, no whole-scene visual approval; source replay nearest-neighbor; per-frame pose changes retained')
 (W/'parts_pixels.json').write_text(json.dumps(summary,indent=2));(W/'parts.raw').write_bytes(allraw);(W/'parts.deflate').write_bytes(packed)
 header='/* GENERATED by scripts/perf/build_boss_parts.py; PERF stage18 only. */\n'
 header+='static const struct {int wing;unsigned off;int w,h,du,dv,lu,lv;} bp_meta[27]={\n'+',\n'.join('{'+','.join(map(str,m))+'}' for m in meta)+'};\n'
 header+='static const unsigned char bp_z[]={\n'+',\n'.join(','.join(str(b) for b in packed[i:i+24]) for i in range(0,len(packed),24))+'};\n#define BP_BYTES '+str(len(allraw))+'u\n'
 (W/'rejected_source/boss_parts_resource.h').write_text(header);print(json.dumps(summary,indent=2))
if __name__=='__main__':main()
