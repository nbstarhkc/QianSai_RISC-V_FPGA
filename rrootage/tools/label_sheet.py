#!/usr/bin/env python3
"""label_sheet.py — labeled contact sheets for every atlas cell + ASCII self-check.

Sheet 1: bullets / ika / shot (28+4+3 cells)
Sheet 2: ship / ring / core / star / smoke / title (20 cells)
Sheet 3: laser (3 types x 8 hues)
Each tile: 8x nearest zoom + name + expected appearance (from the original's
drawShape case / colour table).
"""
import struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ATLAS = 'art2/atlas.bin'
ESZ = 68

EXPECT = {
 'bullet_t0': '三角箭头(尖朝上, 随方向旋转) drawShape case0',
 'bullet_t1': '菱形(随cnt自旋) case1',
 'bullet_t2': '竖长条(随方向旋转) case2',
 'bullet_t3': '正方形描边(随cnt自旋) case3',
 'bullet_t4': '八角形(随cnt自旋) case4',
 'bullet_t5': '宽三角/箭头(随方向旋转) case5',
 'bullet_t6': '六边形(随cnt自旋) case6',
}
COLOR = {'c0':'橙(180,100,50)','c1':'蓝灰(100,100,140)','c2':'紫粉(150,100,120)','c3':'青灰(100,120,150)'}
EXTRA = {
 'ika_t0_c0':'IKA 白蓝 梯形','ika_t0_c1':'IKA 红 梯形','ika_t1_c0':'IKA 白蓝 八角','ika_t1_c1':'IKA 红 八角',
 'shot_c0':'自机弹 白蓝','shot_c1':'自机弹 红','shot_c2':'自机弹 绿',
 'ship_r0':'自机 滚筒相位0 (红核+绿线框)','ship_r1':'自机 相位1(11.25deg)',
 'ship_r2':'自机 相位2(22.5deg)','ship_r3':'自机 相位3(33.75deg)',
 'ship_inv':'自机 无敌帧(只有红核)',
 'ring_t0':'BOSS环 倾斜0 (横向细带)','ring_t1':'BOSS环 倾斜11.25',
 'ring_t2':'BOSS环 倾斜22.5','ring_t3':'BOSS环 倾斜33.75',
 'ring_t0_dmg':'BOSS环 受伤色 倾斜0','ring_t1_dmg':'BOSS环 受伤色 倾斜11.25',
 'ring_t2_dmg':'BOSS环 受伤色 倾斜22.5','ring_t3_dmg':'BOSS环 受伤色 倾斜33.75',
 'core':'核心小方块(240,240,120)','core_dmg':'核心小方块 受伤色',
 'star_big':'star.bmp 加算 (size 1.0)','star_small':'star.bmp 加算 (size 0.5)',
 'smoke_big':'smoke.bmp 加算 (size 0.5)','smoke_small':'smoke.bmp 加算 (size 0.25)',
 'title':'title.bmp 标题(120x36)',
}

import sys as _sys
_sys.path.insert(0, "tools")
from atlas import load_atlas

def load(path):
    cells, order, W, H = load_atlas(path)
    return [(n, cells[n]["rgba"], cells[n]["w"], cells[n]["h"], cells[n]["ax"], cells[n]["ay"], cells[n]["nominal"]) for n in order]

def ascii_art(rgba, cols=14):
    h, w = rgba.shape[:2]
    rows = max(1, int(cols*h/w/2))
    img = Image.fromarray(rgba).convert('L').resize((cols, rows))
    a = np.array(img)
    chars = ' .:-=+*#%@'
    return '\n'.join(''.join(chars[min(9, v*10//256)] for v in row) for row in a)

cells = load(ATLAS)
byname = {c[0]: c for c in cells}

# ---- self-check: ASCII for key cells ----
for nm in ['bullet_t0_c0','bullet_t3_c2','bullet_t5_c1','bullet_t1_c3','ring_t0','ring_t2','ship_r0','core','laser_t1_h0','star_big','smoke_big']:
    if nm in byname:
        _, rgba, w, h, ax, ay, nom = byname[nm]
        print('=== %s  %dx%d nominal=%.2f' % (nm, w, h, nom))
        print(ascii_art(rgba))

def sheet(cellnames, out, cols, zoom=8, tilew=210, tileh=None, note=lambda n: ''):
    tiles = []
    fnt = ImageFont.load_default()
    for nm in cellnames:
        if nm not in byname: continue
        _, rgba, w, h, ax, ay, nom = byname[nm]
        img = Image.fromarray(rgba)
        img = img.resize((max(1,w*zoom), max(1,h*zoom)), Image.NEAREST)
        tw = max(tilew, img.width+16); th = img.height + 34
        t = Image.new('RGB', (tw, th), (30,30,34))
        t.paste(img, ((tw-img.width)//2, 22))
        dr = ImageDraw.Draw(t)
        dr.text((4,4), nm, fill=(240,240,120), font=fnt)
        dr.text((4, th-10), note(nm)[:34], fill=(150,190,240), font=fnt)
        tiles.append(t)
    cw = max(t.width for t in tiles); ch = max(t.height for t in tiles)
    rows = (len(tiles)+cols-1)//cols
    sh = Image.new('RGB', (cw*cols, ch*rows), (18,18,20))
    for i, t in enumerate(tiles):
        sh.paste(t, ((i%cols)*cw, (i//cols)*ch))
    sh.save(out); print('saved', out, sh.size)

bul = ['bullet_t%d_c%d'%(t,c) for t in range(7) for c in range(4)]
sheet(bul, 'art2/labels_bullets.png', 7, zoom=8,
      note=lambda n: '%s | %s' % (EXPECT.get(n.rsplit('_c',1)[0],'?'), COLOR.get('c'+n[-1],'')))
sheet(['ika_t0_c0','ika_t0_c1','ika_t1_c0','ika_t1_c1','shot_c0','shot_c1','shot_c2',
       'ship_r0','ship_r1','ship_r2','ship_r3','ship_inv','core','core_dmg',
       'ring_t0','ring_t1','ring_t2','ring_t3','ring_t0_dmg','ring_t2_dmg',
       'star_big','star_small','smoke_big','smoke_small','title'],
      'art2/labels_units.png', 5, zoom=6, tilew=220, note=lambda n: EXTRA.get(n,''))
las = ['laser_t%d_h%d'%(t,h) for t in range(3) for h in range(8)]
sheet(las, 'art2/labels_laser.png', 8, zoom=6,
      note=lambda n: '激光段 type=%s 色相%d (原版色相每发+12)' % (n[7], int(n.split('_h')[1])))
