"""Bake source PSB skin weights and Unity Idle/Run curves to 64x64 frames.
Requires Pillow, PyYAML, numpy and psd-tools. Sources stay in the Kit ZIP.
The bake evaluates bone curves and two-bone IK targets; Unity shader effects are
not part of this raster pass. Output is DDR-resident, streamed one frame at a time.
"""
import sys,io,math,json,struct,re,logging
from pathlib import Path
if Path('/tmp/kit_bake_libs').exists():sys.path.insert(0,'/tmp/kit_bake_libs')
import numpy as np
from psd_tools import PSDImage
from PIL import Image
from export_kit import Exporter,ROOT,yaml
logging.getLogger('psd_tools').setLevel(logging.ERROR)
FRAMES=8

def matrix(x,y,angle):
 c,s=math.cos(angle),math.sin(angle);return np.array([[c,-s,x],[s,c,y],[0,0,1.]])
def qangle(q):return 2*math.atan2(q['z'],q['w'])
def evaluate(curve,t):
 keys=curve['m_Curve']
 if t<=keys[0]['time']:return keys[0]['value']
 if t>=keys[-1]['time']:return keys[-1]['value']
 for a,b in zip(keys,keys[1:]):
  if t<=b['time']:
   dt=b['time']-a['time'];u=(t-a['time'])/dt
   def one(k):
    av,bv=a['value'][k],b['value'][k];sa,sb=a['outSlope'][k],b['inSlope'][k]
    if not math.isfinite(sa) or not math.isfinite(sb):return av
    return (2*u**3-3*u*u+1)*av+(u**3-2*u*u+u)*dt*sa+(-2*u**3+3*u*u)*bv+(u**3-u*u)*dt*sb
   return {k:one(k) for k in ('x','y','z')}
 raise AssertionError('curve interval')

def world(bones,local):
 result=[None]*len(bones)
 def visit(i):
  if result[i] is None:
   p=bones[i]['parentId'];result[i]=local[i] if p<0 else visit(p)@local[i]
  return result[i]
 for i in range(len(bones)):visit(i)
 return result

def raster(texture,src,dst,indices):
 # One piece is written once per covered pixel before compositing to prevent
 # cracks/shared triangle edges from accumulating alpha twice.
 output=np.zeros((256,256,4),dtype=np.uint8)
 for j in range(0,len(indices),3):
  ids=indices[j:j+3];p=dst[ids,:2];uv=src[ids,:2]
  lo=np.maximum(np.floor(p.min(axis=0)).astype(int),0);hi=np.minimum(np.ceil(p.max(axis=0)).astype(int),255)
  if np.any(lo>hi):continue
  m=np.column_stack((p[1]-p[0],p[2]-p[0]));det=np.linalg.det(m)
  if abs(det)<1e-6:continue
  yy,xx=np.mgrid[lo[1]:hi[1]+1,lo[0]:hi[0]+1];q=np.stack((xx+.5-p[0,0],yy+.5-p[0,1]),axis=-1)
  ab=q@np.linalg.inv(m).T;inside=(ab[...,0]>=-1e-5)&(ab[...,1]>=-1e-5)&(ab.sum(axis=-1)<=1.00001)
  coords=uv[0]+ab[...,0,None]*(uv[1]-uv[0])+ab[...,1,None]*(uv[2]-uv[0])
  tx=np.clip(np.rint(coords[...,0]).astype(int),0,texture.shape[1]-1);ty=np.clip(np.rint(coords[...,1]).astype(int),0,texture.shape[0]-1)
  output[yy[inside],xx[inside]]=texture[ty[inside],tx[inside]]
 return Image.fromarray(output)

def bake(e,person):
 prefab=e.resolve(e.data('Level/SelectCharacter/'+person)['CharacterPrefab'])
 sources=[e.resolve(d['m_SourcePrefab']) for d in e.docs(prefab) if d['__kind__']=='PrefabInstance']
 psb=next(p for p in sources if p.endswith('.psb'))
 raw=e.z.read(psb+'.meta').decode();raw=re.sub(r'^(\s*(?:indices|bones):) *([0-9a-fA-F]+) *$',r'\1 "\2"',raw,flags=re.M)
 meta=yaml.safe_load(raw)['ScriptedImporter'];bones=meta['characterData']['bones'];ppu=meta['textureImporterSettings']['spritePixelsToUnits']
 psd=PSDImage.open(io.BytesIO(e.z.read(psb)));pw,ph=psd.size
 base=[matrix(b['position']['x'],b['position']['y'],qangle(b['rotation'])) for b in bones];rest=world(bones,base);inverse=[np.linalg.inv(m) for m in rest]
 by_name={b['name']:i for i,b in enumerate(bones)};by_guid={b['guid']:i for i,b in enumerate(bones)}
 layers={l.name:l for l in psd};pieces=[]
 for s in reversed(meta['layeredSpriteImportData']):
  if s['name'] not in layers or not s['vertices']:continue
  im=layers[s['name']].topil().convert('RGBA');texture=np.array(im)
  # Layer storage can be a full canvas or a bounding rectangle.
  ox,oy=layers[s['name']].bbox[:2];sx,sy=s['spritePosition']['x'],s['spritePosition']['y']
  points=np.array([[v['position']['x']+sx,v['position']['y']+sy,1.] for v in s['vertices']])
  tex=points.copy();tex[:,0]-=ox;tex[:,1]=ph-tex[:,1]-oy
  weights=np.zeros((len(points),len(bones)))
  for vi,v in enumerate(s['vertices']):
   bw=v['boneWeight']
   for k in range(4):
    w=bw['weight'+str(k)]
    if w:weights[vi,by_guid[s['spriteBone'][bw['boneIndex'+str(k)]]['guid']]]+=w
  indices=np.array(struct.unpack('<'+'I'*(len(s['indices'])//8),bytes.fromhex(s['indices'])))
  pieces.append((texture,points,tex,weights,indices))
 # Global reference origin matches the prefab's imported character offset.
 root_shift_y=rest[0][1,2]
 frames=[]
 for action in ['Idle','Run']:
  clip=e.docs(e.kit+'Art/Animation/'+person+'/'+action+'.anim')[0];duration=clip['m_AnimationClipSettings']['m_StopTime']
  for f in range(FRAMES):
   t=f*duration/FRAMES;positions={};angles={};targets=[]
   for c in clip['m_PositionCurves']:
    value=evaluate(c['curve'],t);name=c['path'].split('/')[-1]
    if name in by_name:
     v=np.array([value['x']*ppu,value['y']*ppu]);i=by_name[name]
     if bones[i]['parentId']<0:v[0]+=pw/2
     positions[i]=v
    elif 'Target' in name:targets.append((c['path'],np.array([value['x']*ppu+pw/2,value['y']*ppu+root_shift_y])))
   for c in clip['m_EulerCurves']:
    name=c['path'].split('/')[-1]
    if name in by_name:angles[by_name[name]]=math.radians(evaluate(c['curve'],t)['z'])
   local=[matrix(*(positions.get(i,[b['position']['x'],b['position']['y']])),angles.get(i,qangle(b['rotation']))) for i,b in enumerate(bones)]
   posed=world(bones,local)
   # Two leg chains and two arm chains in the source rig. Pair their endpoint
   # targets by nearest rest endpoint within each limb group.
   for group,chains in [('LimbSolver2D',[('bone_4','bone_5'),('bone_6','bone_7')]),('New LimbSolver2D',[('bone_8','bone_9'),('bone_10','bone_11')])]:
    candidates=[v for path,v in targets if path.startswith(group)]
    remaining=list(chains)
    while candidates and remaining:
     choices=[]
     for ci,(a,b) in enumerate(remaining):
      if a not in by_name or b not in by_name:continue
      ai,bi=by_name[a],by_name[b];tip=rest[bi]@np.array([bones[bi]['length'],0,1])
      for ti,target in enumerate(candidates):choices.append((np.linalg.norm(tip[:2]-target),ci,ti))
     if not choices:break
     _,ci,ti=min(choices);a,b=remaining.pop(ci);target=candidates.pop(ti);ai,bi=by_name[a],by_name[b]
     anchor=posed[ai][:2,2];vec=target-anchor;dist=np.linalg.norm(vec);l1=bones[ai]['length'];l2=bones[bi]['length']
     dist=np.clip(dist,abs(l1-l2)+.001,l1+l2-.001)
     bend=qangle(bones[bi]['rotation']);sign=1 if bend>=0 else -1
     root_angle=math.atan2(vec[1],vec[0])-sign*math.acos(np.clip((l1*l1+dist*dist-l2*l2)/(2*l1*dist),-1,1))
     elbow=sign*(math.pi-math.acos(np.clip((l1*l1+l2*l2-dist*dist)/(2*l1*l2),-1,1)))
     parent=bones[ai]['parentId'];pa=math.atan2(posed[parent][1,0],posed[parent][0,0]) if parent>=0 else 0
     local[ai]=matrix(local[ai][0,2],local[ai][1,2],root_angle-pa);local[bi]=matrix(l1,0,elbow);posed=world(bones,local)
   canvas=Image.new('RGBA',(256,256));scale=32/ppu*4
   for texture,points,tex,weights,indices in pieces:
    out=np.zeros_like(points)
    for bi in range(len(bones)):
     if np.any(weights[:,bi]):out+=(points@(posed[bi]@inverse[bi]).T)*weights[:,bi,None]
    out[:,0]=(out[:,0]-pw/2)*scale+128;out[:,1]=232-out[:,1]*scale
    canvas.alpha_composite(raster(texture,tex,out,indices))
   frames.append(canvas.resize((64,64),Image.Resampling.LANCZOS))
 return frames

def main():
 e=Exporter(ROOT.parent/'survivors-roguelike-kit-1.7.zip');out=ROOT/'art/kit/animation';out.mkdir(parents=True,exist_ok=True);data=bytearray()
 for who in ['Fighter','Assassin','Mage']:
  images=bake(e,who)
  for i,im in enumerate(images):im.save(out/f'{who}_{i:02d}.png');data.extend(im.tobytes('raw','BGRA'))
  images[0].save(out/f'{who}.gif',save_all=True,append_images=images[1:],duration=125,loop=0,disposal=2)
  print('Baked',who,len(images),'frames',flush=True)
 (ROOT/'firmware/kit/player_frames.bin').write_bytes(data)
 (ROOT/'firmware/kit/player_frames.S').write_text('.section .rodata.kit_player,"a"\n.balign 16\n.global kit_player_frames\nkit_player_frames:\n.incbin "firmware/kit/player_frames.bin"\n')
 (out/'bake.json').write_text(json.dumps(dict(frames_per_action=FRAMES,actions=['Idle','Run'],characters=['Fighter','Assassin','Mage'],width=64,height=64,bytes=len(data),source='PSB layers/skin weights, Unity curves, two-bone IK',limitations=['Unity material/shader effects excluded']),indent=2)+'\n')
if __name__=='__main__':main()
