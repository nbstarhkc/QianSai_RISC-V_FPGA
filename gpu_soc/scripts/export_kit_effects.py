"""Export referenced Kit 1.7 visual parameters, composite skills and death frames.
Needs Pillow, PyYAML and numpy. Static assets remain in the DDR application.
Shader arithmetic is evaluated in RGBA8; HDR edge channels saturate on output.
"""
from pathlib import Path
import io,json,math,yaml
import numpy as np
from PIL import Image,ImageOps,ImageDraw
from export_kit import Exporter,ROOT,ATTACKS
from kit_shadows import ground_shadow

def rgba(v):return tuple(round(min(1,max(0,v[c]))*255) for c in 'rgba')
def argb(v):
 r,g,b,a=rgba(v);return a<<24|r<<16|g<<8|b

def main():
 ex=Exporter(ROOT.parent/'survivors-roguelike-kit-1.7.zip')
 manifest=json.loads((ROOT/'art/kit/manifest.json').read_text())
 out=ROOT/'art/kit/effects';out.mkdir(exist_ok=True)
 data=bytearray();records=[];audit={'skills':[],'enemies':[]}
 def append(im,name,world=None):
  index=len(records);offset=len(data);data.extend(im.tobytes('raw','BGRA'))
  w,h=im.size;dw,dh,cx,cy=world or (w,h,0,0)
  box=im.getchannel('A').getbbox() or (0,0,0,0)
  crop=box[0]|box[1]<<8|(box[2]-box[0])<<16|(box[3]-box[1])<<24
  records.append((offset,w,h,round(dw*256),round(dh*256),round(cx*256),round(cy*256),crop))
  if name:im.save(out/(name+'.png'))
  return index
 def sprite(ref):
  if ref['guid']=='a86470a33a6bf42c4b3595704624658b' and ref['guid'] not in ex.guid:
   audit['missing_prop_shadow_guid']=ref['guid']
   image=Image.new('RGBA',(64,64));ImageDraw.Draw(image).ellipse((1,1,62,62),fill='white')
   return image,(.5,.5),64
  path=ex.resolve(ref);image=Image.open(io.BytesIO(ex.z.read(path))).convert('RGBA')
  meta=yaml.safe_load(ex.z.read(path+'.meta'))['TextureImporter'];s=meta
  if meta['spriteMode']==2 and ref['fileID']!=21300000:
   s=next(v for v in meta['spriteSheet']['sprites'] if v['internalID']==ref['fileID'])
   r=s['rect'];x,y,w,h=[int(r[k]) for k in ('x','y','width','height')];image=image.crop((x,image.height-y-h,x+w,image.height-y))
  alignment=s.get('alignment',meta.get('alignment',0))
  pivots=[(.5,.5),(0,1),(.5,1),(1,1),(0,.5),(1,.5),(0,0),(.5,0),(1,0)]
  pivot=pivots[alignment] if alignment<9 else (s.get('pivot',meta.get('spritePivot'))['x'],s.get('pivot',meta.get('spritePivot'))['y'])
  return image,pivot,meta['spritePixelsToUnits']
 def composite(path,name,object_name=None):
  docs=ex.docs(path);trans={d['__file_id__']:d for d in docs if d['__kind__']=='Transform'}
  go_trans={d['m_GameObject']['fileID']:d for d in trans.values()}
  names={d['__file_id__']:d['m_Name'] for d in docs if d['__kind__']=='GameObject'}
  def matrix(t):
   p=t['m_LocalPosition'] if t['m_Father']['fileID'] else {'x':0,'y':0};q=t['m_LocalRotation'];s=t['m_LocalScale'];angle=2*math.atan2(q['z'],q['w']);c=math.cos(angle);sn=math.sin(angle)
   m=np.array([[c*s['x'],-sn*s['y'],p['x']],[sn*s['x'],c*s['y'],p['y']],[0,0,1]])
   parent=t['m_Father']['fileID'];return matrix(trans[parent])@m if parent else m
  layers=[];bounds=[]
  for d in docs:
   if d['__kind__']!='SpriteRenderer' or not d.get('m_Enabled',1):continue
   if object_name and names[d['m_GameObject']['fileID']]!=object_name:continue
   im,pivot,ppu=sprite(d['m_Sprite']);w,h=im.size
   m=matrix(go_trans[d['m_GameObject']['fileID']])@np.array([[1/ppu,0,-w*pivot[0]/ppu],[0,-1/ppu,h*(1-pivot[1])/ppu],[0,0,1]])
   m=np.diag([32,-32,1])@m
   corners=m@np.array([[0,w,0,w],[0,0,h,h],[1,1,1,1]])
   bounds.extend(corners[:2].T);layers.append((d,im,m))
  lo=np.min(bounds,axis=0);hi=np.max(bounds,axis=0);extent=hi-lo;center=(lo+hi)/2
  tex=np.maximum(1,np.minimum(64,np.ceil(extent))).astype(int)
  # Bake complete hierarchy including six BothSide children and Random stretch.
  canvas=Image.new('RGBA',tuple(tex));pixel_to_world=np.array([[extent[0]/tex[0],0,lo[0]],[0,extent[1]/tex[1],lo[1]],[0,0,1]])
  for d,im,m in sorted(layers,key=lambda l:l[0].get('m_SortingOrder',0)):
   arr=np.asarray(im).astype(np.uint16);arr=arr*np.array(rgba(d['m_Color']),dtype=np.uint16)//255;im=Image.fromarray(arr.astype('uint8'))
   inv=np.linalg.inv(m)@pixel_to_world
   warped=im.transform(tuple(tex),Image.Transform.AFFINE,tuple(inv[:2].flatten()),Image.Resampling.BICUBIC)
   canvas=Image.alpha_composite(canvas,warped)
  sid=append(canvas,name,(*extent,*center))
  return sid,docs,len(layers)
 skills=[]
 for name in ATTACKS:
  path=ex.resolve(ex.data('Skill/AttackSkill/'+name+'Skill')['SkillPrefab']);sid,docs,nlayers=composite(path,name)
  trails=[d for d in docs if d['__kind__']=='TrailRenderer' and d.get('m_Enabled',1)]
  angle=next((d['_spriteDefaultAngle']-90 for d in docs if '_spriteDefaultAngle' in d),0)
  tr=trails[0] if trails else {};params=tr.get('m_Parameters',{});curve=params.get('widthCurve',{}).get('m_Curve',[{'value':0}]);grad=params.get('colorGradient',{})
  color0=argb(grad['key0']) if grad else 0;color1=argb(grad['key1']) if grad else 0
  frames=round(tr.get('m_Time',0)*60);width=round(curve[0]['value']*params.get('widthMultiplier',1)*32*256)
  skills.append((sid,round(-angle*256/360),frames,width,color0,color1))
  audit['skills'].append(dict(name=name,source=path[len(ex.prefix):],layers=nlayers,geometry=records[sid],rotation_degrees=-angle,trail=tr.get('m_Parameters'),trail_seconds=tr.get('m_Time',0)))
 slow,_,_=composite(ex.kit+'Prefabs/Buff/SlowBuff.prefab','SlowBuff')
 # Neutral one-pixel texture for shaded trail ribbons and source quad shadows.
 white=append(Image.new('RGBA',(1,1),(255,255,255,255)),'white')
 noise_guid='6e75b6128bb492846857bf4a52a2d076'
 noise=Image.open(io.BytesIO(ex.z.read(ex.guid[noise_guid]))).convert('RGB')
 enemies=[]
 for e in manifest['enemies']:
  sp=manifest['sprites'][e['sprite']];im=Image.open(ROOT/'art/kit'/sp['preview']).convert('RGBA');w,h=im.size
  docs=ex.docs(ex.prefix+e['source']);sr=next(d for d in docs if d['__kind__']=='SpriteRenderer')
  mat=ex.docs(ex.resolve(sr['m_Materials'][0]))[0]['m_SavedProperties'];floats={k:v for item in mat['m_Floats'] for k,v in item.items()};colors={k:v for item in mat['m_Colors'] for k,v in item.items()}
  source,pivot,ppu=sprite(sr['m_Sprite']);box=source.getchannel('A').getbbox();cropped=source.crop(box);scaled=ImageOps.contain(cropped,im.size,Image.Resampling.LANCZOS)
  # The original shader samples noise at the sprite's atlas UV coordinates.
  original=Image.open(io.BytesIO(ex.z.read(ex.prefix+sp['source'])));nr=noise.resize(original.size,Image.Resampling.BILINEAR)
  rect=sp.get('rect')
  if rect:
   x,y,rw,rh=[int(rect[k]) for k in ('x','y','width','height')];nr=nr.crop((x,original.height-y-rh,x+rw,original.height-y))
  nr=nr.crop(box).resize(scaled.size,Image.Resampling.BILINEAR).getchannel('R')
  mask=Image.new('L',im.size,255);mask.paste(nr,((w-scaled.width)//2,h-scaled.height));values=np.asarray(mask)/255
  pixels=np.asarray(im);first=len(records)
  for frame in range(18):
   cut=frame/18;arr=pixels.copy();arr[values<cut]=0;edge=(values>=cut)&(values<cut+.05);arr[edge,:3]=rgba(colors['_EdgeColor'])[:3]
   append(Image.fromarray(arr),e['name']+'_death_'+str(frame) if frame in (0,8,16) else None)
  # Soft foot-anchored projection/contact, baked into a single cache slot.
  shadow,shadow_world=ground_shadow(im)
  shadow_id=append(shadow,e['name']+'_shadow',shadow_world)
  scale=colors['_ShadowScale'];offset=colors['_ShadowOffset'];strength=floats['_DistortionStrength'];freq=floats['_DistortionFrequency']
  local_width=source.width/ppu;local_center=(.5-pivot[0])*local_width
  amp=round(strength*scaled.width/(cropped.width/ppu)*256)
  phase0=round((local_center-local_width/2)*freq*256/(2*math.pi));phase1=round((local_center+local_width/2)*freq*256/(2*math.pi))
  rate=round(floats['_TimeSpeed']*freq*256*256/(2*math.pi*60))
  # Offsets are projected into the same 32px/Unity-unit game space as movement.
  enemies.append((first,shadow_id,amp,phase0,phase1,rate,round(scale['r']*256),round(scale['g']*256),round(offset['r']*32*256),round(-offset['g']*32*256),argb(colors['_ShadowColor'])))
  audit['enemies'].append(dict(name=e['name'],material=ex.resolve(sr['m_Materials'][0])[len(ex.prefix):],noise=noise_guid,distortion=floats,colors=colors,death_frames=18,geometry='quad endpoint shear; tight mesh interior not retained'))
 # Destructible props use a separate 0.35s shadow fade and 0.3s noise dissolve.
 prop_path=ex.kit+'Prefabs/DropOut/Prop.prefab'
 prop_base,_,_=composite(prop_path,'Prop','Prop')
 # Record the missing original shadow reference before deriving our own.
 composite(prop_path,'PropShadowSourceFallback','Shadow')
 geometry=records[prop_base][:7];offset,w,h,dw,dh,cx,cy=geometry
 prop=Image.frombytes('RGBA',(w,h),bytes(data[offset:offset+w*h*4]),'raw','BGRA')
 shadow,shadow_world=ground_shadow(prop,(dw/256,dh/256,cx/256,cy/256))
 prop_shadow=append(shadow,'PropShadow',shadow_world)
 prop_mat=ex.docs(ex.kit+'Art/Matrials/Prop.mat')[0]['m_SavedProperties']
 ref=next(d['_NoiseTex']['m_Texture'] for d in prop_mat['m_TexEnvs'] if '_NoiseTex' in d)
 prop_noise=Image.open(io.BytesIO(ex.z.read(ex.resolve(ref)))).convert('RGB').resize((w,h),Image.Resampling.BILINEAR)
 values=np.asarray(prop_noise)[:,:,0]/255;pixels=np.asarray(prop);prop_death=len(records)
 for frame in range(18):
  cut=frame/18;arr=pixels.copy();arr[values<cut]=0;arr[(values>=cut)&(values<cut+.05),:3]=255
  append(Image.fromarray(arr),None,(dw/256,dh/256,cx/256,cy/256))
 audit['prop']={'body':prop_base,'shadow':prop_shadow,'death':prop_death,'dissolve_seconds':.3,'shadow_seconds':.35,'noise_guid':ref['guid']}
 player_raw=(ROOT/'firmware/kit/player_frames.bin').read_bytes()
 player_shadows=[]
 for character in range(3):
  start=character*16*16384
  im=Image.frombytes('RGBA',(64,64),player_raw[start:start+16384],'raw','BGRA')
  shadow,shadow_world=ground_shadow(im,(64,64,0,-10))
  player_shadows.append(append(shadow,'PlayerShadow'+str(character),shadow_world))
 audit['shadows']={'method':'alpha projection + offline feathering + contact occlusion, ground layer before bodies','direction':[.18,.18],'max_texture_pixels':1024,'player_sprites':player_shadows,'source_difference':'intentional softer foot-anchored replacement of constant-colour tight-mesh shadows'}
 map_mat=ex.docs(ex.kit+'Art/Matrials/Map.mat')[0]['m_SavedProperties']
 brightness=next(v['_Brightness'] for v in map_mat['m_Floats'] if '_Brightness' in v)
 audit['map_brightness']=brightness
 fw=ROOT/'firmware/kit';(fw/'effects.bin').write_bytes(data)
 h='''/* Generated by export_kit_effects.py; original source: art/kit/LICENSE. */
#ifndef KIT_EFFECTS_H
#define KIT_EFFECTS_H
#include <stdint.h>
typedef struct {uint32_t offset;uint16_t w,h;int32_t dw,dh,cx,cy;uint32_t crop;} KitVisualSprite;
typedef struct {uint16_t sprite;int16_t direction_offset;uint16_t trail_frames,trail_width;uint32_t trail_start,trail_end;} KitSkillVisual;
typedef struct {uint16_t death,shadow_sprite,amplitude;int16_t phase0,phase1;uint16_t rate,sx,sy;int16_t ox,oy;uint32_t shadow;} KitEnemyVisual;
extern const uint32_t kit_effect_pixels[];
extern const uint32_t kit_player_crops[48];
extern const uint16_t kit_player_shadows[3];
extern const KitVisualSprite kit_visual_sprites[];
extern const KitSkillVisual kit_skill_visuals[9];
extern const KitEnemyVisual kit_enemy_visuals[28];
'''+f'#define KIT_PROP_BASE {prop_base}\n#define KIT_PROP_SHADOW {prop_shadow}\n#define KIT_PROP_DEATH {prop_death}\n#define KIT_MAP_BRIGHTNESS {round(brightness*256)}u\n#define KIT_SLOW_VISUAL {slow}\n#define KIT_WHITE_VISUAL {white}\n#define KIT_EFFECT_BYTES {len(data)}u\n#endif\n'
 (fw/'effects.h').write_text(h)
 c='#include "effects.h"\n'
 for typ,name,vals in [('KitVisualSprite','kit_visual_sprites',records),('KitSkillVisual','kit_skill_visuals',skills),('KitEnemyVisual','kit_enemy_visuals',enemies)]:
  c+='const '+typ+' '+name+'[]={\n'+''.join('{'+','.join(str(v) for v in row)+'},\n' for row in vals)+'};\n'
 player_raw=(fw/'player_frames.bin').read_bytes();player_crops=[]
 for frame in range(48):
  im=Image.frombytes('RGBA',(64,64),player_raw[frame*16384:(frame+1)*16384],'raw','BGRA');b=im.getchannel('A').getbbox();assert b
  player_crops.append(b[0]|b[1]<<8|(b[2]-b[0])<<16|(b[3]-b[1])<<24)
 c+='const uint32_t kit_player_crops[48]={'+','.join(map(str,player_crops))+'};\n'
 c+='const uint16_t kit_player_shadows[3]={'+','.join(map(str,player_shadows))+'};\n'
 (fw/'effects.c').write_text(c)
 (fw/'effects_pixels.S').write_text('.section .rodata.kit_effect_pixels,"a"\n.balign 16\n.global kit_effect_pixels\nkit_effect_pixels:\n.incbin "firmware/kit/effects.bin"\n')
 audit['bytes']=len(data);audit['limitations']=['RGBA8 clamp of HDR','Nearest hardware affine sampling; 64px maximum source dimension','Enemy shader quad endpoint shear approximates tight mesh vertex deformation','TrailRenderer ribbons sampled at fixed simulation steps','Unused DistortedSprite and Trail shaders have no material references in supplied kit; not injected into original prefabs']
 (out/'manifest.json').write_text(json.dumps(audit,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
 print('Exported',len(records),'effect images;',len(data),'DDR bytes;',len(skills),'skill hierarchies;',len(enemies),'enemy materials.')
if __name__=='__main__':main()
