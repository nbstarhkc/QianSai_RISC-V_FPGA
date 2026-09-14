"""Reproducibly export the supplied Unity Kit 1.7 data and referenced sprites.
Run with Python + Pillow + PyYAML. No Unity installation or network is needed.
Unity GUID and sprite fileID/rect references are resolved strictly; a missing
reference is an error rather than a silent replacement with an unrelated image.
"""
from pathlib import Path
import argparse
import hashlib
import io
import json
import re
import struct
import zipfile
import yaml
from PIL import Image, ImageOps, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
ATTRS = ['Might','Armor','HPMax','Recovery','Cooldown','Area','SkillSpeed',
         'Duration','Amount','MoveSpeed','Magnet','Growth','Greed','Curse']
ATTACKS = ['BothSide','Bouncing','Chain','CircularAttack','CircularMotion',
           'FourCorner','InsideScope','Random','ToNearest']

def unity_docs(raw):
    raw = re.sub(r'^(\s*(?:UpgradeAttributeModValue|mRequireGold|mAttributeChangeValue):) *([0-9a-fA-F]+) *$', r'\1 "\2"',raw,flags=re.M)
    raw = re.sub(r'^%[^\n]*\n', '', raw, flags=re.M)
    raw = re.sub(r'^--- !u!\d+ &(-?\d+).*$', r'---\n__file_id__: \1', raw, flags=re.M)
    result=[]
    for doc in yaml.safe_load_all(raw):
        if not doc: continue
        fid=doc.pop('__file_id__',0)
        for kind,value in doc.items():
            value=dict(value);value['__kind__']=kind;value['__file_id__']=fid
            result.append(value)
    return result

def cstr(v): return json.dumps(str(v),ensure_ascii=True)
def ident(v): return re.sub('[^A-Za-z0-9_]','_',v).upper()

class Exporter:
    def __init__(self,path):
        self.archive=path;self.z=zipfile.ZipFile(path)
        self.prefix=next(n for n in self.z.namelist() if n.endswith('/LICENSE')).rsplit('/',1)[0]+'/'
        self.kit=self.prefix+'Assets/RGame/RoguelikeKit/'
        self.guid={};self.cache={};self.sprites=[];self.pixels=bytearray();self.sprite_keys={}
        for name in self.z.namelist():
            if name.endswith('.meta'):
                m=re.search(r'^guid: (\w+)',self.z.read(name).decode('utf8','replace'),re.M)
                if m:self.guid[m[1]]=name[:-5]
        self.out=ROOT/'art/kit';self.out.mkdir(parents=True,exist_ok=True)
        self.fw=ROOT/'firmware/kit';self.fw.mkdir(parents=True,exist_ok=True)
    def docs(self,path):
        if path not in self.cache:self.cache[path]=unity_docs(self.z.read(path).decode('utf-8-sig'))
        return self.cache[path]
    def resolve(self,ref):
        if not ref or not ref.get('guid'):return None
        return self.guid[ref['guid']]
    def obj(self,path):
        return next(d for d in self.docs(path) if d['__kind__']=='MonoBehaviour')
    def data(self,suffix):return self.obj(self.kit+'ScriptableObjects/DataSO/'+suffix+'.asset')
    def sprite_ref(self,prefab):
        refs=[d['m_Sprite'] for d in self.docs(prefab) if d.get('m_Sprite',{}).get('guid')]
        if not refs:raise ValueError('No sprite in '+prefab)
        return refs[0]
    def sprite(self,ref,label,size=(32,32),opaque=False):
        key=(ref['guid'],ref['fileID'],size,opaque)
        if key in self.sprite_keys:return self.sprite_keys[key]
        path=self.resolve(ref)
        im=Image.open(io.BytesIO(self.z.read(path))).convert('RGBA')
        meta=yaml.safe_load(self.z.read(path+'.meta'))['TextureImporter']
        rect=None
        if meta['spriteMode']==2 and ref['fileID']!=21300000:
            matches=[s for s in meta['spriteSheet']['sprites'] if s['internalID']==ref['fileID']]
            if len(matches)!=1:raise ValueError(f'Unresolved sprite {path} {ref["fileID"]}')
            rect=matches[0]['rect'];x,y,w,h=[int(rect[k]) for k in ('x','y','width','height')]
            if x<0 or y<0 or x+w>im.width or y+h>im.height:raise ValueError('Invalid sprite rect')
            im=im.crop((x,im.height-y-h,x+w,im.height-y))
        if not opaque:
            # Remove empty margins but retain every component and alpha edge.
            box=im.getchannel('A').getbbox()
            if not box:raise ValueError('Empty referenced image: '+path)
            im=im.crop(box)
            im=ImageOps.contain(im,size,Image.Resampling.LANCZOS)
            canvas=Image.new('RGBA',size)
            canvas.paste(im,((size[0]-im.width)//2,size[1]-im.height))
            im=canvas
        else:
            im=im.resize(size,Image.Resampling.LANCZOS)
            base=Image.new('RGBA',size,(30,52,30,255));base.alpha_composite(im);im=base
        raw=im.tobytes('raw','BGRA')
        while len(self.pixels)%16:self.pixels.append(0)
        offset=len(self.pixels);self.pixels.extend(raw)
        box=im.getchannel('A').getbbox() or (0,0,0,0)
        sid=len(self.sprites);self.sprite_keys[key]=sid
        filename=f'{sid:03d}_{ident(label).lower()}.png';im.save(self.out/filename)
        self.sprites.append(dict(id=sid,name=label,source=path[len(self.prefix):],guid=ref['guid'],
             file_id=ref['fileID'],rect=rect,width=size[0],height=size[1],offset=offset,
             crop=[box[0],box[1],box[2]-box[0],box[3]-box[1]],preview=filename))
        return sid
    def missing_exp(self,ref,name):
        # Kit 1.7 references a GUID absent from the supplied archive.
        # Record the gap explicitly; do not substitute another original sprite.
        im=Image.new('RGBA',(24,24));d=ImageDraw.Draw(im)
        d.polygon([(12,2),(20,10),(12,22),(4,10)],fill=(70,210,255,255),outline=(180,245,255,255))
        sid=len(self.sprites);offset=len(self.pixels);self.pixels.extend(im.tobytes('raw','BGRA'))
        filename=f'{sid:03d}_missing_exp.png';im.save(self.out/filename)
        self.sprites.append(dict(id=sid,name=name,source=None,guid=ref['guid'],file_id=ref['fileID'],rect=None,
            width=24,height=24,offset=offset,crop=[4,2,17,21],preview=filename,
            limitation='Original GUID missing in Kit 1.7; generated placeholder gem'))
        return sid
    def run(self):
        # Keep complete serialized data alongside compact, typed runtime tables.
        raw={n[len(self.kit):]:self.docs(n) for n in sorted(self.z.namelist())
             if n.startswith(self.kit+'ScriptableObjects/') and n.endswith('.asset')}
        attacks=[];attributes=[];players=[];enemies=[];waves=[];levels=[];pickups=[];powers=[]
        for d in self.docs(self.kit+'Prefabs/UI/MainMenu/PowerUp_Panel.prefab'):
            if 'mAttributeName' not in d:continue
            def ints(k):
                b=bytes.fromhex(d[k] or '');return list(struct.unpack('<'+'i'*(len(b)//4),b))
            powers.append(dict(name=d['mAttributeName'],max_level=d['mMaxLevel'],cost=ints('mRequireGold'),value=ints('mAttributeChangeValue')))
        powers.sort(key=lambda p:ATTRS.index(p['name']))
        for name in ATTACKS:
            d=self.data('Skill/AttackSkill/'+name+'Skill');p=self.resolve(d['SkillPrefab'])
            buffs=[self.resolve(x['_baseBuff']) for x in self.docs(p) if x.get('_baseBuff',{}).get('guid')]
            buff=Path(buffs[0]).stem if buffs else ''
            attacks.append(dict(buff={'BurnBuff':1,'SlowBuff':2,'FreezingBuff':3}.get(buff,0),name=name,key=d['Key'],mix=ATTRS.index(d['MixAttributeSkillKey']),
                velocity=round(d['Velocity']*256),duration=round(d['Duration']*60),
                cooldown=round(d['CD']*60),damage=d['Damage'],amount=d['Amount'],area=d['Area'],
                upgrades=[[v['skillAttributeType'],v['IntValue']] for v in d['UpgradeAttribute']],
                icon=self.sprite(d['SkillIcon'],name+'_icon'),
                sprite=self.sprite(self.sprite_ref(p),name+'_effect')))
        for name in ATTRS:
            d=self.data('Skill/AttributeSkill/'+name)
            rawhex=re.search(r'^  UpgradeAttributeModValue: *(.*)$',self.z.read(self.kit+'ScriptableObjects/DataSO/Skill/AttributeSkill/'+name+'.asset').decode(),re.M)[1].strip()
            b=bytes.fromhex(rawhex)
            attributes.append(dict(name=name,upgrades=list(struct.unpack('<'+'i'*(len(b)//4),b)),
                 icon=self.sprite(d['SkillIcon'],name+'_icon')))
        for name in ['Fighter','Assassin','Mage']:
            d=self.data('Level/SelectCharacter/'+name);p=self.resolve(d['CharacterPrefab'])
            begin=next(x['_beginSkillKey'] for x in self.docs(p) if '_beginSkillKey' in x)
            players.append(dict(name=name,price=d.get('SellingPrice',0),
                skill=ATTACKS.index(begin.removesuffix('Skill')),
                sprite=self.sprite(d['CharacterImage'],name,(32,48)),
                portrait=self.sprite(d['CharacterImage'],name+'_portrait',(64,96)),
                animation='Unity skeleton; static portrait fallback pending bake'))
        for path in sorted(self.z.namelist()):
            if not path.startswith(self.kit+'Prefabs/Enemy/') or not path.endswith('.prefab'):continue
            docs=self.docs(path);base=next((d for d in docs if '_valueConfig' in d),None)
            if base is None:continue
            config=self.resolve(base['_valueConfig']);stat=self.obj(config)
            values={v['ValueName']:v['DefaultValue'] for v in stat['ValueDefinitions']}
            scripts=[Path(self.resolve(d['m_Script'])).stem for d in docs if d.get('m_Script',{}).get('guid')]
            name=Path(config).stem;name=name.removesuffix('Stat')
            boss='/Boss/' in config or 'Box' in base.get('_dropKeys',[])
            weapon=next((d for d in docs if Path(self.resolve(d.get('m_Script')) or '').stem=='EnemyRangeWeapon'),{})
            magic_sprite=0;magic_speed=0
            if weapon:
                magic=self.kit+'Prefabs/Enemy/Magic/'+weapon['_magicKey']+'.prefab'
                magic_sprite=self.sprite(self.sprite_ref(magic),weapon['_magicKey'],(16,16))
                magic_speed=round(next(x['velocity'] for x in self.docs(magic) if 'velocity' in x)*256)
            enemies.append(dict(magic_sprite=magic_sprite,magic_speed=magic_speed,name=name,values=values,kind=2 if 'ChargeEnemy' in scripts else 1 if 'RangeEnemy' in scripts else 0,
                boss=int(boss),scripts=scripts,drops=base.get('_dropKeys',[]),weapon=weapon,
                sprite=self.sprite(self.sprite_ref(path),name,(48,48) if boss else (32,32)),source=path[len(self.prefix):]))
        # Pool keys are authoritative; prefab filenames can differ (e.g. 'Bat 1').
        pool_map={}
        for path,docs in raw.items():
            for d in docs:
                def visit(value):
                    if isinstance(value,dict):
                        for k,v in value.items():
                            if isinstance(v,(dict,list)):visit(v)
                        refs=[self.guid.get(v['guid']) for v in value.values() if isinstance(v,dict) and v.get('guid')]
                        keys=[v for k,v in value.items() if isinstance(v,str) and k.lower() in ('key','poolkey')]
                        for k in keys:
                            for ref in refs:
                                for i,e in enumerate(enemies):
                                    if self.prefix+e['source']==ref:pool_map[k]=i
                    elif isinstance(value,list):
                        for v in value:visit(v)
                visit(d)
        for i,e in enumerate(enemies):pool_map.setdefault(e['name'],i)
        stage=self.data('Level/Stages/Stage1')
        for ref in stage['SpawnSets']:
            d=self.obj(self.resolve(ref));curve=d['IntensityCurve']['m_Curve']
            entries=[]
            for entry in d['Entries']:
                key=entry['PoolKey']
                if key not in pool_map:raise ValueError('Unresolved spawn pool key: '+key)
                entries.append([pool_map[key],entry['Weight']])
            waves.append(dict(name=d['m_Name'],start=round(d['StartTime']*60),end=round(d['EndTime']*60),
                rate=round(d['BaseRatePerSecond']*65536/60),count=d['Count'],radius=round(d['CircleRadius']*32),
                pattern=d['Pattern'],entries=entries,
                curve=[[round(k['time']*65536),round(k['value']*65536),round(k['inSlope']*65536),round(k['outSlope']*65536)] for k in curve]))
        waves.sort(key=lambda w:w['start'])
        for name in ['FirstLevel','SecondLevel']:
            d=self.data('Level/SelectLevel/'+name)
            levels.append(dict(name=name,description=d['LevelDescription'],
                 map=self.resolve(d['MapConfig'])[len(self.prefix):],stage=self.resolve(d['StageConfig'])[len(self.prefix):],
                 preview=self.sprite(d['PreviewImage'],name,(128,72))))
        m=self.data('Level/Map/Map1');map_tiles=[]
        for i,t in enumerate(m['tiles']):map_tiles.append([self.sprite(t['sprite'],'terrain_'+str(i),(32,32),True),t['weight']])
        for path in sorted(self.z.namelist()):
            if not path.startswith(self.kit+'Prefabs/') or not path.endswith('.prefab'):continue
            if not any(k in path for k in ('DropOut','Drop/','Prop/')):continue
            refs=[d for d in self.docs(path) if d.get('m_Sprite',{}).get('guid')]
            if refs:
                ref=refs[0]['m_Sprite'];name=Path(path).stem
                sid=self.missing_exp(ref,name) if name in ('Exp40','Exp80') and ref['guid'] not in self.guid else self.sprite(ref,name,(24,24))
                pickups.append(dict(name=name,sprite=sid,
                  source=path[len(self.prefix):],components=self.docs(path)))
        manifest=dict(source=self.archive.name,sha256=hashlib.sha256(self.archive.read_bytes()).hexdigest(),
            powers=powers,attacks=attacks,attributes=attributes,players=players,enemies=enemies,waves=waves,levels=levels,
            map=dict(width=m['Width'],height=m['Height'],props=m['PropCount'],tiles=map_tiles),
            pickups=pickups,sprites=self.sprites,atlas_bytes=len(self.pixels),serialized=raw)
        (self.out/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n')
        (self.out/'LICENSE').write_bytes(self.z.read(self.prefix+'LICENSE'))
        (self.fw/'atlas.bin').write_bytes(self.pixels)
        if len(self.pixels)>0xe0000:raise ValueError('Atlas exceeds reserved DMA window')
        self.emit(manifest)
        cols=8;thumbw=126;thumbh=120
        sheet=Image.new('RGB',(cols*thumbw,((len(self.sprites)+cols-1)//cols)*thumbh),(22,27,32));draw=ImageDraw.Draw(sheet)
        for s in self.sprites:
            im=Image.open(self.out/s['preview']);im=ImageOps.contain(im,(96,92),Image.Resampling.NEAREST)
            x=s['id']%cols*thumbw;y=s['id']//cols*thumbh
            sheet.paste(im,(x+(thumbw-im.width)//2,y),im)
            draw.text((x+3,y+98),s['name'][:19],fill='white')
        sheet.save(self.out/'contact.png')
        print(f'Exported {len(attacks)} skills, {len(attributes)} attributes, {len(enemies)} enemies, {len(waves)} spawn sets; {len(self.sprites)} sprites / {len(self.pixels)} bytes.')
    def emit(self,m):
        h='''/* Generated from Kit 1.7 by scripts/export_kit.py. See art/kit/LICENSE. */
#ifndef KIT_DATA_H
#define KIT_DATA_H
#include <stdint.h>
typedef struct {uint32_t offset;uint16_t w,h;uint8_t x,y,cw,ch;} KitSprite;
typedef struct {uint8_t kind;int16_t value;} KitUpgrade;
typedef struct {const char *name;uint16_t icon,sprite;uint8_t mix,amount,buff;int16_t damage,area;uint32_t velocity;uint16_t duration,cooldown;KitUpgrade upgrade[10];} KitAttack;
typedef struct {const char *name;uint16_t icon;uint8_t count;int16_t upgrade[5];} KitAttribute;
typedef struct {const char *name;uint16_t price,sprite,portrait;uint8_t skill;} KitPlayer;
typedef struct {const char *name;uint16_t sprite,hp,speed,damage,cooldown,range,magic_sprite,magic_speed;uint8_t kind,boss,drop;} KitEnemyDef;
typedef struct {uint8_t max_level;uint16_t cost[5];int16_t value[5];} KitPower;
typedef struct {uint8_t enemy;uint16_t weight;} KitSpawnEntry;
typedef struct {int32_t time,value,in_slope,out_slope;} KitCurveKey;
typedef struct {uint32_t start,end,rate;uint16_t count,radius;uint8_t pattern,nentries,nkeys;KitSpawnEntry entries[4];KitCurveKey curve[4];} KitWave;
'''
        for i,a in enumerate(ATTRS):h+=f'#define KA_{ident(a)} {i}\n'
        for i,a in enumerate(ATTACKS):h+=f'#define KS_{ident(a)} {i}\n'
        for key,typename,symbol in [('sprites','KitSprite','sprites'),('attacks','KitAttack','attacks'),('attributes','KitAttribute','attributes'),('players','KitPlayer','players'),('enemies','KitEnemyDef','enemy_defs'),('waves','KitWave','waves')]:
            h+=f'#define KIT_{key.upper()} {len(m[key])}\nextern const {typename} kit_{symbol}[{len(m[key])}];\n'
        mirror_ids={a['sprite'] for a in m['attacks']}|{a['icon'] for a in m['attacks']}|{e['sprite'] for e in m['enemies']}|{e['magic_sprite'] for e in m['enemies'] if e['magic_speed']}
        mirror_offsets=[];mirror_end=len(self.pixels)
        for sp in self.sprites:
            if sp['id'] in mirror_ids:mirror_offsets.append(mirror_end);mirror_end+=sp['width']*sp['height']*4
            else:mirror_offsets.append(sp['offset'])
        h+=f'#define KIT_TILE_BYTES {mirror_end}u\nextern const uint32_t kit_mirror_offsets[KIT_SPRITES];\n'
        h+=f'#define KIT_ATLAS_BYTES {len(self.pixels)}u\n#define KIT_MAP_W {m["map"]["width"]*32}\n#define KIT_MAP_H {m["map"]["height"]*32}\n'
        h+='extern const KitPower kit_powers[14];\nextern const uint32_t kit_atlas[];\nextern const uint16_t kit_terrain[6][2];\nextern const uint16_t kit_pickup_sprites[8];\n#endif\n'
        c='#include "data.h"\n'
        c+='const KitSprite kit_sprites[]={\n'+''.join('{%d,%d,%d,%s},\n'%(s['offset'],s['width'],s['height'],','.join(map(str,s['crop']))) for s in m['sprites'])+'};\n'
        c+='const KitAttack kit_attacks[]={\n'
        for a in m['attacks']:
            c+='{'+','.join([cstr(a['name']),str(a['icon']),str(a['sprite']),str(a['mix']),str(a['amount']),str(a['buff']),str(a['damage']),str(a['area']),str(a['velocity']),str(a['duration']),str(a['cooldown'])])+',{'+','.join('{%d,%d}'%tuple(u) for u in a['upgrades'])+'}},\n'
        c+='};\nconst KitAttribute kit_attributes[]={\n'
        for a in m['attributes']:c+='{'+cstr(a['name'])+f',{a["icon"]},{len(a["upgrades"])},'+'{'+','.join(map(str,a['upgrades']))+'}},\n'
        c+='};\nconst KitPlayer kit_players[]={\n'
        for a in m['players']:c+='{'+cstr(a['name'])+','+','.join(str(a[k]) for k in ['price','sprite','portrait','skill'])+'},\n'
        c+='};\nconst KitEnemyDef kit_enemy_defs[]={\n'
        for e in m['enemies']:
            v=e['values'];drop=3 if 'Box' in e['drops'] else 1 if 'Exp80' in e['drops'] else 0
            c+='{'+cstr(e['name'])+','+','.join(map(str,[e['sprite'],v['HP'],v['Speed'],v['Attack'],max(1,round(v['AttackCD']*60/1000)),v.get('AttackRange',1)*32,e['magic_sprite'],e['magic_speed'],e['kind'],e['boss'],drop]))+'},\n'
        c+='};\nconst KitWave kit_waves[]={\n'
        for w in m['waves']:
            if len(w['entries'])>4 or len(w['curve'])>4:raise ValueError('Expand wave table capacity')
            c+='{'+','.join(str(w[k]) for k in ['start','end','rate','count','radius','pattern'])+f',{len(w["entries"])},{len(w["curve"])},'+'{'+','.join('{'+','.join(map(str,v))+'}' for v in w['entries'])+'},{'+','.join('{'+','.join(map(str,v))+'}' for v in w['curve'])+'}},\n'
        c+='};\nconst uint16_t kit_terrain[6][2]={'+','.join('{%d,%d}'%tuple(t) for t in m['map']['tiles'])+'};\n'
        # Expose lookup by name in manifest until the pickup prefab list is audited.
        names={p['name']:p['sprite'] for p in m['pickups']}
        c+='const uint16_t kit_pickup_sprites[8]={'+','.join(str(names.get(k,0)) for k in ['Exp40','Exp80','ReplyHp','TreasureBox','Suck','Purse','Purse','Prop'])+'};\n'
        c+='const uint32_t kit_mirror_offsets[KIT_SPRITES]={'+','.join(map(str,mirror_offsets))+'};\n'
        c+='const KitPower kit_powers[14]={\n'+''.join('{'+str(p['max_level'])+',{'+','.join(map(str,p['cost']))+'},{'+','.join(map(str,p['value']))+'}},\n' for p in m['powers'])+'};\n'
        (self.fw/'data.h').write_text(h);(self.fw/'data.c').write_text(c)
        (self.fw/'atlas.S').write_text('.section .rodata.kit_atlas,"a"\n.balign 16\n.global kit_atlas\nkit_atlas:\n.incbin "firmware/kit/atlas.bin"\n')

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('archive',nargs='?',type=Path,default=ROOT.parent/'survivors-roguelike-kit-1.7.zip')
    Exporter(ap.parse_args().archive).run()
