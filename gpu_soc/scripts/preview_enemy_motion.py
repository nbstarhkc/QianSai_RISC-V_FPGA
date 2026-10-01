"""Host reconstruction of the old shear and current rigid enemy animation.
Uses the real C affine sampler and source atlas. This is not an HDMI recording.
Run on Linux with gcc, Pillow and numpy; no board access or FPGA build.
"""
import ctypes as c
from pathlib import Path
import subprocess
import tempfile
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT=Path(__file__).resolve().parents[1]

class Sprite(c.Structure):
    _fields_=[('offset',c.c_uint32),('w',c.c_uint16),('h',c.c_uint16),
              ('x',c.c_uint8),('y',c.c_uint8),('cw',c.c_uint8),('ch',c.c_uint8)]

class EnemyVisual(c.Structure):
    _fields_=[(name,typ) for name,typ in [('death',c.c_uint16),('shadow',c.c_uint16),
       ('amplitude',c.c_uint16),('phase0',c.c_int16),('phase1',c.c_int16),
       ('rate',c.c_uint16),('sx',c.c_uint16),('sy',c.c_uint16),
       ('ox',c.c_int16),('oy',c.c_int16),('color',c.c_uint32)]]

class Affine(c.Structure):
    _fields_=[(n,c.c_int32) for n in ['u','v','du','dv','ru','rv']]+[
              (n,c.c_uint16) for n in ['x','y','w','h','tw','th']]

def main():
    with tempfile.TemporaryDirectory(prefix='enemy-preview-') as temp:
        lib=Path(temp)/'preview.so'
        subprocess.run(['gcc','-shared','-fPIC','-DKIT_HOST','-O2',
            'firmware/affine.c','firmware/kit/visual.c','firmware/kit/runtime.c',
            'firmware/kit/data.c','firmware/kit/effects.c','-o',str(lib)],cwd=ROOT,check=True)
        dll=c.CDLL(str(lib));sprites=(Sprite*71).in_dll(dll,'kit_sprites')
        enemy=(EnemyVisual*28).in_dll(dll,'kit_enemy_visuals')[23];sprite=sprites[52]
        sine=[round(256*np.sin(i*2*np.pi/128)) for i in range(128)]
        # Read the exact integer trig table rather than a floating approximation.
        import re
        text=(ROOT/'firmware/trig.h').read_text()
        sine=[int(v) for v in re.search(r'trig_sin\[128\]\s*=\s*\{([^}]+)',text)[1].split(',') if v.strip()]
        atlas=np.frombuffer((ROOT/'firmware/kit/atlas.bin').read_bytes(),dtype='<u4')
        pixels=atlas[sprite.offset//4:sprite.offset//4+sprite.w*sprite.h].reshape(sprite.h,sprite.w)
        font=ImageFont.truetype(str(ROOT/'art/fonts/wqy-microhei.ttc'),18)
        frames=[]
        for frame in range(0,126,3):
            phase=(frame*enemy.rate)>>8
            left=int(sine[((phase+enemy.phase0)>>1)&127]*enemy.amplitude/256)
            right=int(sine[((phase+enemy.phase1)>>1)&127]*enemy.amplitude/256)
            old_bob=int(-(left+right)/2);old_shear=int(-(right-left)/sprite.w)
            bob,shear=c.c_int32(),c.c_int32()
            dll.kit_enemy_wobble(23,phase,c.byref(bob),c.byref(shear))
            canvas=Image.new('RGB',(512,304),(18,27,30));draw=ImageDraw.Draw(canvas)
            for column,(b,s,label) in enumerate([(old_bob,old_shear,'修改前：逐列剪切'),(bob.value,shear.value,'修改后：整张移动')]):
                a=Affine();assert dll.affine_make(c.byref(a),sprite.w,sprite.h,32*256,32*256+b,sprite.w*256,sprite.h*256,0,0,s)
                yy,xx=np.mgrid[0:a.h,0:a.w]
                u=(a.u+xx*a.du+yy*a.ru)>>16;v=(a.v+xx*a.dv+yy*a.rv)>>16
                valid=(u>=0)&(u<sprite.w)&(v>=0)&(v<sprite.h)
                block=np.zeros(u.shape,dtype=np.uint32);block[valid]=pixels[v[valid],u[valid]]
                rgba=np.stack([(block>>16)&255,(block>>8)&255,block&255,block>>24],axis=-1).astype('uint8')
                tile=Image.new('RGBA',(64,64),(26,80,45,255));tile.alpha_composite(Image.fromarray(rgba),(a.x,a.y))
                canvas.paste(tile.convert('RGB').resize((256,256),Image.Resampling.NEAREST),(column*256,42))
                draw.text((column*256+20,10),label,font=font,fill='white')
            frames.append(canvas)
        out=ROOT/'logs/frames';out.mkdir(parents=True,exist_ok=True)
        frames[0].save(out/'enemy_motion_comparison.png')
        frames[0].save(out/'enemy_motion_comparison.gif',save_all=True,append_images=frames[1:],duration=50,loop=0)
        print('Host source-atlas comparison:',out/'enemy_motion_comparison.gif')

if __name__=='__main__':main()
