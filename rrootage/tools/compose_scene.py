#!/usr/bin/env python3
"""compose_scene.py — rRootage scene compositor at NATIVE pixel scale.

Reads art2/atlas.bin (bake_shapes2 output) and composites a scene using exactly
the semantics of our engine:
  * op7 affine  : per-pixel inverse transform with incremental stepping
  * op5 ADD     : out = src_rgb * (src_a * alpha/255)/255 + dst   (saturating)
Sampling is bilinear here (the original rotates with GL_LINEAR); the RTL reads
the sprite from BRAM with nearest sampling — documented difference.
Usage: python compose_scene.py <out.png> [scene]
"""
import struct, math, sys
import numpy as np
from PIL import Image

ATLAS = 'art2/atlas.bin'
SW, SH = 640, 480
FIELD_X0, FIELD_X1 = 160, 480          # original: side boards are 160 px black
PX = 38.6274

import sys as _sys
_sys.path.insert(0, "tools")
from atlas import load_atlas

def make_blitter(canvas):
    H, W = canvas.shape[:2]
    def blit(name, cx, cy, rot=0.0, scale=1.0, alpha=255):
        c = cells[name]
        sp = c['rgba']
        h, w = sp.shape[:2]
        ax, ay = c['ax'], c['ay']          # world origin inside the cell
        th = math.radians(rot)
        ca, sa = math.cos(th), math.sin(th)
        # cell corners relative to the anchor, scaled and rotated
        cor = []
        for (px_, py_) in [(-ax, -ay), (w-ax, -ay), (w-ax, h-ay), (-ax, h-ay)]:
            X = (px_*ca - py_*sa)*scale + cx
            Y = (px_*sa + py_*ca)*scale + cy
            cor.append((X, Y))
        x0 = int(min(p[0] for p in cor))-1; x1 = int(max(p[0] for p in cor))+2
        y0 = int(min(p[1] for p in cor))-1; y1 = int(max(p[1] for p in cor))+2
        x0 = max(x0, 0); y0 = max(y0, 0); x1 = min(x1, W); y1 = min(y1, H)
        if x1 <= x0 or y1 <= y0: return
        ys, xs = np.mgrid[y0:y1, x0:x1]
        # inverse transform: screen -> cell coords (u = x from anchor, v = y)
        dx = (xs - cx)/scale; dy = (ys - cy)/scale
        u = ca*dx + sa*dy + ax
        v = -sa*dx + ca*dy + ay
        # bilinear sample
        u0 = np.floor(u).astype(int); v0 = np.floor(v).astype(int)
        fu = (u - u0)[:, :, None]; fv = (v - v0)[:, :, None]
        ok = (u >= -0.5) & (u < w+0.5) & (v >= -0.5) & (v < h+0.5)
        uc = np.clip(u0, 0, w-1); vc = np.clip(v0, 0, h-1)
        uc1 = np.clip(u0+1, 0, w-1); vc1 = np.clip(v0+1, 0, h-1)
        p00 = sp[vc, uc]; p10 = sp[vc, uc1]; p01 = sp[vc1, uc]; p11 = sp[vc1, uc1]
        top = p00*(1-fu) + p10*fu
        bot = p01*(1-fu) + p11*fu
        s = top*(1-fv) + bot*fv
        a = (s[:, :, 3:4]*(alpha/255.0)/255.0)*ok[:, :, None]
        canvas[y0:y1, x0:x1] += s[:, :, :3]*a
        np.clip(canvas, 0, 255, out=canvas)
    return blit

def new_canvas():
    c = np.zeros((SH, SW, 3), np.float32)
    c[:, :FIELD_X0] = (2, 3, 5)
    c[:, FIELD_X1:] = (2, 3, 5)
    c[:, FIELD_X0:FIELD_X1] = (5, 7, 13)
    rng = np.random.default_rng(11)
    for _ in range(180):
        y = rng.integers(2, SH-2); x = rng.integers(FIELD_X0+2, FIELD_X1-2)
        v = rng.integers(14, 34)
        c[y, x] = (v, v+3, v+9)
    return c

cells, _order, _W, _H = load_atlas(ATLAS)
canvas = new_canvas()
blit = make_blitter(canvas)

def boss(x, y, cnt, dmg=False, rings=4):
    blit('core_dmg' if dmg else 'core', x, y)
    for i in range(rings):
        cy = y - (0.5 - 0.2*i)*PX
        d1 = (cnt*(4+i)) & 1023
        d2 = int((math.sin((cnt*(5+i) % 1024)*6.28/1024)*256)//4) & 1023
        frame = (d2 // 256) % 4
        nm = ('ring_t%d_dmg' if dmg else 'ring_t%d') % frame
        blit(nm, x, cy, rot=d1*360/1024)

def laser_column(x, y_bottom, n, base_hue, t=1):
    """the beam is a column of 0.41-unit segments, hue walking by 12 each"""
    for k in range(n):
        hue = (base_hue + k*12) & 255
        h = (hue // 32) % 8
        blit('laser_t%d_h%d' % (t, h), x, y_bottom - k*15.8, alpha=255)

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'art2/sim_boss.png'
    scene = sys.argv[2] if len(sys.argv) > 2 else 'boss'

    if scene in ('boss', 'max'):
        BX, BY, cnt = 320, 96, 37
        # boss diffuse flash: star + smoke, additive, random spin
        blit('star_big',   BX,      BY, rot=23,  scale=0.75, alpha=120)
        blit('smoke_big',  BX,      BY, rot=101, scale=0.9,  alpha=90)
        boss(BX, BY, cnt, dmg=False)
        # bullets: types 3 (square outline) and 1 (diamond) in the four colours
        rng = np.random.default_rng(5)
        for ring in range(4):
            n = 16 + ring*5
            r = 46 + ring*30
            for k in range(n):
                a = k*2*math.pi/n + (cnt*0.21 if ring % 2 else -cnt*0.21)
                x = BX + math.cos(a)*r*1.42
                y = BY + 34 + math.sin(a)*r*0.80
                if 16 < y < SH-20 and 12 < x < SW-12:
                    t = [3, 1, 3, 4][ring]
                    cc = [2, 3, 0, 1][ring]
                    sz = 0.30 + rng.random()*0.10          # original: base*0.875..1.25
                    r2 = 0 if t in (3, 1, 4) else rng.random()*360
                    blit('bullet_t%d_c%d' % (t, cc), x, y, rot=r2, scale=sz/0.36)
        # spiral arms
        for arm in range(4):
            for k in range(14):
                a = cnt*0.5 + arm*math.pi/2 + k*0.40
                x = BX + math.sin(a)*(26+k*13)*1.3
                y = BY + 40 + (k*13) % 250
                if 16 < y < SH-24:
                    sz = 0.30 + rng.random()*0.08
                    blit('bullet_t5_c3' if arm % 2 else 'bullet_t0_c0', x, y,
                         rot=(math.degrees(a)+90) % 360 if arm % 2 == 0 else 0,
                         scale=sz/0.36)
        # player laser column
        laser_column(320, 400, 12, 40, t=1)
        laser_column(320, 400, 12, 40, t=0) if False else None
        # ship + shots
        blit('ship_r%d' % ((cnt // 3) % 4), 320, 440)
        for k in range(3):
            blit('shot_c0', 320, 396 - k*20)
        blit('bomb_f2' if False else 'star_small', 240, 250, rot=70, scale=0.6, alpha=150)
        blit('smoke_small', 400, 200, rot=15, scale=0.8, alpha=140)

    Image.fromarray(canvas.astype(np.uint8)).save(out)
    print('saved', out)
    # 3x zoom crop around the boss so shapes can be inspected
    im = Image.fromarray(canvas.astype(np.uint8))
    crop = im.crop((BX-90, BY-70, BX+90, BY+90)).resize((180*3, 160*3), Image.NEAREST)
    crop.save(out.replace('.png', '_bosszoom3x.png'))
    print('saved', out.replace('.png', '_bosszoom3x.png'))

main()
