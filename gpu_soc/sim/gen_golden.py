#!/usr/bin/env python3
"""Generate ge_frontend TB stimulus + golden expected files (frozen spec).

Mirrors firmware/rastertest.c's frontend phase exactly:
  64 elements (mixed valid/off-screen/hit/oob), one motion step, one expand.
Golden applies the same motion math, then builds the 20-word descriptors.
Outputs (sim/): angle.hex, elem.hex, shape.hex, palette.hex,
  exp_motion.txt, exp_events.txt, exp_expand.txt
"""
import math, os

OUT = os.path.dirname(os.path.abspath(__file__))
N = 64
ATLAS = 0x00300000
TEX_A, TEX_B, TEX_D = ATLAS + 0x0000, ATLAS + 0x1000, ATLAS + 0x3000
FB2, FE_OUT = 0x00400000, 0x00E80000
MASK = 0xFFFFFFFF

pal = [0xFF000000 | ((i*16) & 0xFF) << 16 | ((255 - i*16) & 0xFF) << 8 | ((i*8) & 0xFF) for i in range(256)]
with open(os.path.join(OUT, 'palette.hex'), 'w') as f:
    for v in pal:
        f.write(f'{v:08x}\n')

# ---- angle table: Q1.15 sin/cos, i*2pi/1024 ----
angles = []
for i in range(1024):
    th = 2 * math.pi * i / 1024.0
    c = max(-32768, min(32767, int(round(math.cos(th) * 32768.0))))
    s = max(-32768, min(32767, int(round(math.sin(th) * 32768.0))))
    angles.append((c & 0xFFFF, s & 0xFFFF))
with open(os.path.join(OUT, 'angle.hex'), 'w') as f:
    for c, s in angles:
        f.write(f'{(c << 16) | s:08x}\n')

# ---- shapes: 0=TEX_A 16x16 anchor 8; 1=TEX_B 32x32 anchor 16; 2=TEX_D 8x8 ----
shapes = [(TEX_A, 16, 16, 8, 8), (TEX_B, 32, 32, 16, 16), (TEX_D, 8, 8, 4, 4)]
with open(os.path.join(OUT, 'shape.hex'), 'w') as f:
    for tex, tw, th, ax, ay in shapes:
        # 第 4 字 = 纹理步长比例 Q2.14 = 贴图尺寸/映射后目标尺寸。

        # 仿真里没有 640x480->480x360 映射(那是固件侧),所以比例 = 1.0。

        f.write(f'{tex:08x}\n{(th << 16) | tw:08x}\n{(ay << 16) | ax:08x}\n{(16384 << 16) | 16384:08x}\n')



# ---- palette ----
with open(os.path.join(OUT, 'palette.hex'), 'w') as f:
    for i in range(16):
        f.write(f'{0xFF000000 | (i*16) << 16 | (255 - i*16) << 8 | i*8:08x}\n')

# ---- elements ----
elems = []
for i in range(N):
    shape = i % 3
    color = (i * 5) & 15
    ang = (i * 137) & 1023
    flags = 0 if (i % 8 == 7) else 1
    mvx = ((i * 37) & 255) - 128
    mvy = ((i * 53) & 255) - 128
    if i == 60:   px, py, flags = 320 << 16, 180 << 16, 1
    elif i == 61: px, py, flags = 5000 << 16, 100 << 16, 1
    elif i == 62: px, py, flags = -300 * 65536, -40 * 65536, 1
    elif i == 63: px, py, flags = 600 * 65536, 330 * 65536, 1
    else:         px, py = ((i % 10) * 60) << 16, ((i // 10) * 45) << 16
    elems.append({
        'x': px & MASK, 'y': py & MASK,
        'e2': ((mvy & 0xFFFF) << 16) | (mvx & 0xFFFF),
        'e3': (shape << 24) | ((ang & 1023) << 14) | ((flags & 63) << 8) | (color & 255),
        'shape': shape, 'ang': ang, 'flags': flags,
        'mvx': mvx & MASK, 'mvy': mvy & MASK, 'color': color,
    })
with open(os.path.join(OUT, 'elem.hex'), 'w') as f:
    for e in elems:
        for w in (e['x'], e['y'], e['e2'], e['e3']):
            f.write(f'{w:08x}\n')

# ---- golden motion (bit-exact RTL semantics) ----
def s32(v): return v - 0x100000000 if v & 0x80000000 else v
motion = []
events = []
def s16(v): return (v & 0xFFFF) - 0x10000 if v & 0x8000 else (v & 0xFFFF)
for e in elems:
    x = (e['x'] + (s16(e['mvx']) << 8)) & MASK
    y = (e['y'] + (s16(e['mvy']) << 8)) & MASK
    sx, sy = s32(x), s32(y)
    oob = sx > (640 << 16) or sx < -(640 << 16) or sy > (360 << 16) or sy < -(360 << 16)
    dx, dy = sx - (320 << 16), sy - (180 << 16)
    hit = (not oob) and -(8 << 16) <= dx <= (8 << 16) and -(8 << 16) <= dy <= (8 << 16)
    oflags = (e['e3'] >> 8) & 0xFF
    # RTL: oob -> {old[7:3], 1, old[1:0], 0}; else -> {old[7:3], old[2], hit|old[1], old[0]}
    if oob: nflags = (oflags & 0x3C) | 4 | (oflags & 2)
    else:   nflags = (oflags & 0x3D) | (2 if hit else 0)
    e3n = (e['e3'] & 0xFFFFC000) | ((nflags & 0x3F) << 8) | (e['e3'] & 0xFF)
    motion.append((x, y, e3n))
    if hit:  events.append(0x01000000 | (elems.index(e) & 0x3FF))
    if oob:  events.append(0x02000000 | (elems.index(e) & 0x3FF))
with open(os.path.join(OUT, 'exp_motion.txt'), 'w') as f:
    for i, (x, y, e3n) in enumerate(motion):
        f.write(f'M {i} {x:08x} {y:08x} {e3n:08x}\n')
with open(os.path.join(OUT, 'exp_events.txt'), 'w') as f:
    for ev in events:
        f.write(f'E {ev:08x}\n')

# ---- golden expand (post-motion state) ----
lines = []
for i, e in enumerate(elems):
    flags = (motion[i][2] >> 8) & 0x3F
    if not (flags & 1):
        continue
    shape = e['shape']
    tex, tw, th, ax, ay = shapes[shape]
    ang = e['ang']
    c, s = angles[ang & 1023]
    c = s16(c)              # Q1.15 values are 16-bit signed
    s = s16(s)
    dudx = (c << 1) & MASK
    dudy = (s << 1) & MASK
    dvdx = (-(s << 1)) & MASK
    dvdy = (c << 1) & MASK
    scr_x = s32(motion[i][0]) >> 16
    scr_y = s32(motion[i][1]) >> 16
    dsxs = scr_x - ax        # signed, no masking before the onscreen test
    dsys = scr_y - ay
    # clip to the screen (mirrors ge_frontend): destination, visible w/h and the
    # texture origin all shift by the clipped amount
    dx0 = max(0, -dsxs)
    dy0 = max(0, -dsys)
    dx1 = max(0, (dsxs + tw) - 640)
    dy1 = max(0, (dsys + th) - 360)
    vis_w = tw - dx0 - dx1
    vis_h = th - dy0 - dy1
    if vis_w <= 0 or vis_h <= 0:
        continue
    cdsx, cdsy = dsxs + dx0, dsys + dy0
    dst = (FB2 + ((cdsy * 2560) & MASK) + ((cdsx << 2) & MASK)) & MASK
    color = e['color']
    tint = pal[color & 255]
    u0 = (32768 + dx0 * s32(dudx) + dy0 * s32(dudy)) & MASK


    v0 = (32768 + dx0 * s32(dvdx) + dy0 * s32(dvdy)) & MASK


    w = [4, tex, dst, vis_w, vis_h, 0, 2560, 0, 0, 0, 32,
         (th << 16) | tw, u0, v0, dudx, dvdx, dudy, dvdy, tint,
         0x80000000 | ((((flags >> 4) & 3) + 3) << 24)]   # engine op = family + 3
    addr = (FE_OUT + len(lines) * 80) & MASK
    lines.append(f'D {addr:08x} ' + ' '.join(f'{v:08x}' for v in w))
with open(os.path.join(OUT, 'exp_expand.txt'), 'w') as f:
    for ln in lines:
        f.write(ln + '\n')
print(f'generated: {len(motion)} motion, {len(events)} events, {len(lines)} descriptors')
