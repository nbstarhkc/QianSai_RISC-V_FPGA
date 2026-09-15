#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""render_sim.py — 把 boss_sim.exe 的场景输出渲染成 PNG。

用法：
  python tools/render_sim.py <scene.txt> <out_prefix> [--frames 100,200] [--start 0]

数据来源：sim/boss_sim.exe 的 stdout。
渲染顺序与层级照抄 rr.c 的 IN_GAME 分支：
    drawBackground → drawBoss → drawLasers → drawShots → drawBulletsWake
    → drawFrags → drawShip → drawBullets → boards(drawBossState)
坐标：pos 是 1/10000 屏幕像素；屏幕 x = 320 + pos.x/10000*PX，
屏幕 y = 240 + pos.y/10000*PX（原版 drawShape 的 -pos.y/RATIO 是 OpenGL 向上坐标，
screen 再翻一次，所以等价于 +pos.y）。

②b-2 的 boss 状态机动画（crBpn/crBpl/drawLinePart、CHANGE 的 /128、DESTROIED 的
翼板衰减）在这里按 boss.cc 的 drawBoss 逐条实现。
"""
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from atlas import load_atlas           # noqa: E402
import compose_boss as CB              # noqa: E402

PX = 38.6274
RATIO = 10000.0
NOMINAL_BULLET = 0.36
NOMINAL_LASER = 0.41

# degutil.c 的 sctbl（环的摆动相位用它）
SCT = [int(math.sin(i * (6.28 / 1024)) * 256) for i in range(1024 + 256)]

CREATING, ATTACKING, CHANGE, LAST_ATTACK, DESTROIED, DESTROIED_END = range(6)
BOSS_PATTERN_CHANGE_CNT = 100
BOSS_SHIELD_MAX = 70000


class Scene(object):
    def __init__(self, path):
        self.frames = {}
        self.header = None
        self.shape = {'E': {}, 'N': {}, 'W': {}, 'K': {}}
        self.ngroups = 0
        self.stage_info = None
        with open(path, 'r', encoding='utf-8', errors='replace') as f:
            for line in f:
                p = line.split()
                if not p:
                    continue
                k = p[0]
                if k == 'H':
                    self.header = p[1:]
                elif k == 'C':
                    self.ngroups = int(p[1])
                elif k == 'E':
                    self.shape['E'][int(p[1])] = [float(v) for v in p[3:]]
                elif k == 'N':
                    self.shape['N'][int(p[1])] = [float(v) for v in p[3:]]
                elif k == 'W':
                    self.shape['W'][(int(p[1]), int(p[2]), int(p[3]))] = [float(v) for v in p[4:]]
                elif k == 'K':
                    self.shape['K'][(int(p[1]), int(p[2]), int(p[3]))] = [float(v) for v in p[4:]]
                elif k == 'R':
                    self.stage_info = {'stage': int(p[1]), 'mode': int(p[2]),
                                       'seed': int(p[3]), 'rank': float(p[4])}
                elif k == 'S' and self.frames:
                    f = self.frames[max(self.frames)]
                    f['shell'] = {
                        'status': int(p[1]), 'slc': int(p[2]), 'mode': int(p[3]),
                        'stage': int(p[4]), 'score': int(p[5]),
                        'titleCnt': int(p[7]) if len(p) > 7 else 0,
                        'clears': ([int(x, 16) for x in p[8:18]] + [0] * 10)[:10],
                    }
                elif k == 'T':
                    t = int(p[1])
                    self.frames[t] = {
                        'f': t,
                        'nf': int(p[2]), 'state': int(p[3]),
                        'bx': int(p[4]), 'by': int(p[5]), 'bd': int(p[6]),
                        'shield': int(p[7]), 'cnt': int(p[8]),
                        'rgb': (int(p[9]), int(p[10]), int(p[11])),
                        'stateCnt': int(p[12]) if len(p) > 12 else 0,
                        'patternIdx': int(p[13]) if len(p) > 13 else 0,
                        'patternCnt': int(p[14]) if len(p) > 14 else 0,
                        'boss_diffuse': int(p[15]) if len(p) > 15 else 0,
                        'bullets': [], 'wing': {}, 'ewing': {},
                        'lasers': [], 'frags': [], 'shell': None, 'tree_diffuse': {},
                    }
                elif k == 'D' and self.frames:
                    self.frames[max(self.frames)]['tree_diffuse'][int(p[1])] = int(p[2])
                elif k in 'PLFB' and self.frames:
                    f = self.frames[max(self.frames)]
                    if k == 'B':
                        f['bullets'].append({
                            'x': int(p[1]), 'y': int(p[2]), 'd': int(p[3]),
                            'shapeType': int(p[4]), 'shape': int(p[5]),
                            'color': int(p[6]), 'size': float(p[7]), 'cnt': int(p[8]),
                        })
                    elif k == 'P':
                        f['player'] = {
                            'x': int(p[1]), 'y': int(p[2]), 'd': float(p[3]),
                            'invCnt': int(p[4]), 'laserCnt': int(p[5]),
                            'bombCnt': int(p[6]), 'laserWidth': int(p[7]),
                        }
                    elif k == 'L':
                        f['lasers'].append({
                            'x': int(p[1]), 'y': int(p[2]), 'color': int(p[3]),
                            'cnt': int(p[4]), 'type': int(p[5]),
                        })
                    elif k == 'F':
                        f['frags'].append({
                            'x': float(p[1]), 'y': float(p[2]), 'z': float(p[3]),
                            'width': float(p[4]), 'd1': int(p[5]), 'd2': int(p[6]),
                            'rgb': (int(p[7]), int(p[8]), int(p[9])),
                        })
                elif k == 'Z' and self.frames:
                    self.frames[max(self.frames)]['wing'][(int(p[1]), int(p[2]))] = float(p[3])
                elif k == 'Y' and self.frames:
                    self.frames[max(self.frames)]['ewing'][(int(p[1]), int(p[2]))] = float(p[3])

    @staticmethod
    def to_screen(px_, py_, pz_=0.0):
        m = 15.0 / (15.0 - pz_)
        return (320.0 + (px_ / RATIO) * PX * m, 240.0 + (py_ / RATIO) * PX * m)


def draw_boss(canvas, sc, f, bx, by):
    """boss.cc 的 drawBoss：CREATING/CHANGE 用 crBpn/crBpl，DESTROIED 用实时 wing size。"""
    state = f['state']
    stateCnt = f['stateCnt']
    # boss.cc: bossShape.diffuse > 0 且 state < DESTROIED 时，中心画两枚 star
    bdf = f.get('boss_diffuse', 0)
    if bdf > 0 and state < DESTROIED:
        jit = (f['f'] * 97) % 256
        CB.blit(canvas, 'star_big', bx, by, rot=(f['f'] * 37) % 360,
                scale=(bdf + 256) / 500.0, alpha=bdf)
        CB.blit(canvas, 'star_big', bx, by, rot=(f['f'] * 61) % 360,
                scale=(bdf + jit) / 500.0, alpha=bdf)
    for t in range(sc.ngroups):
        flat = sc.shape['N'].get(t)
        eps = sc.shape['E'].get(t)
        if not flat:
            continue
        pos = [(flat[i * 3], flat[i * 3 + 1], flat[i * 3 + 2])
               for i in range(len(flat) // 3)]
        n = len(pos)
        bpn = n - 1
        crBpn = crBpl = 0
        if state in (CREATING, CHANGE):
            crBpn = (bpn + 1) * (BOSS_PATTERN_CHANGE_CNT - stateCnt - 1) // BOSS_PATTERN_CHANGE_CNT
            per = BOSS_PATTERN_CHANGE_CNT // (bpn + 1)
            if per > 0:
                crBpl = 255 - (stateCnt % per * 256) // per

        def P3(p):
            # 注意单位：bx/by 是屏幕像素，而 to_screen 收的是 1/10000 屏幕像素。
            # 这里必须用 boss 的 pos（f['bx']）而不是它的像素位置 —— 否则整棵树
            # 会被画到屏幕中央（y≈240）而不是 boss 所在处，看着像一张贴死的图。
            return Scene.to_screen(f['bx'] + p[0] * RATIO, f['by'] + p[1] * RATIO, p[2])

        for j in range(bpn):
            p1 = P3(pos[j])
            p2 = P3(pos[j + 1])
            if state == CREATING:
                if j == crBpn:
                    fpart = crBpl / 256.0
                    p2 = (p1[0] + (p2[0] - p1[0]) * fpart, p1[1] + (p2[1] - p1[1]) * fpart)
                    CB.blit_line(canvas, p1, p2)
                elif j < crBpn:
                    CB.blit_line(canvas, p1, p2)
                if crBpn == bpn:
                    draw_wing(canvas, sc, f, t, j, p1, p2, crBpl / 255.0)
            elif state == CHANGE:
                CB.blit_line(canvas, p1, p2)
                if crBpn == bpn:
                    draw_wing(canvas, sc, f, t, j, p1, p2, crBpl / 128.0)
            elif state in (ATTACKING, LAST_ATTACK, DESTROIED):
                CB.blit_line(canvas, p1, p2)
                draw_wing(canvas, sc, f, t, j, p1, p2, f['wing'].get((t, j), 0.0))
            # DESTROIED_END: 骨架与翼板都不画（原版 switch 没有这个 case）
            tdf = f['tree_diffuse'].get(t, 0)
            if tdf > 0 and state != CHANGE and state < DESTROIED:
                # boss.cc: drawStar(0, x2,y2,z2, df,df,df, (df+256)/900) 两枚（第二枚带抖动）
                jit = (f['f'] * 89 + j * 31) % 256
                CB.blit(canvas, 'smoke_big', p2[0], p2[1], rot=(f['f'] * 53) % 360,
                        scale=2.0 * (tdf + 256) / 900.0, alpha=tdf)
                CB.blit(canvas, 'smoke_big', p2[0], p2[1], rot=(f['f'] * 71 + j * 17) % 360,
                        scale=2.0 * (tdf + jit) / 900.0, alpha=tdf)

        last = P3(pos[bpn])
        if eps:
            for j in range(len(eps) // 2):
                pe = Scene.to_screen(bx + eps[j * 2] * RATIO, by + eps[j * 2 + 1] * RATIO, 0.0)
                if state == CREATING:
                    if crBpn == bpn:
                        fpart = crBpl / 256.0
                        pe2 = (last[0] + (pe[0] - last[0]) * fpart,
                               last[1] + (pe[1] - last[1]) * fpart)
                        CB.blit_line(canvas, last, pe2)
                        draw_ewing(canvas, sc, t, j, last, pe, crBpl / 255.0)
                elif state == CHANGE:
                    CB.blit_line(canvas, last, pe)
                    if crBpn == bpn:
                        draw_ewing(canvas, sc, t, j, last, pe, crBpl / 128.0)
                elif state in (ATTACKING, LAST_ATTACK, DESTROIED):
                    CB.blit_line(canvas, last, pe)
                    draw_ewing(canvas, sc, t, j, last, pe, f['ewing'].get((t, j), 0.0))
    # 核心：环 + core —— 原版 drawCore:  cy = y - CORE_HEIGHT*2.5 + i*CORE_HEIGHT，
    # 环绕 Z 自转 d1=(cnt*(4+i))&1023、绕 X 摆动 d2=sctbl[(cnt*(5+i))&1023]/4。
    # 之前这里是从静态合成图抄来的固定 cell + 固定 rot，等于一张贴死的图。
    cnt = f['cnt']
    dmg = tuple(f['rgb']) != (240, 240, 120)
    for i in range(4):
        cy = by + (0.5 - 0.2 * i) * PX
        d1 = (cnt * (4 + i)) & 1023
        d2 = (SCT[(cnt * (5 + i)) & 1023] // 4) & 1023
        frame = (d2 // 256) % 4
        cell = ('ring_t%d_dmg' if dmg else 'ring_t%d') % frame
        CB.blit(canvas, cell, bx, cy, rot=d1 * 360.0 / 1024.0)
    CB.blit(canvas, 'core_dmg' if dmg else 'core', bx, by)


def draw_wing(canvas, sc, f, t, j, p1, p2, size):
    """boss.cc: drawBossWing（两个子翼，各一个四边形 -> 两个三角形）"""
    if size <= 0.001:
        return
    for kk in (0, 1):
        w = sc.shape['W'].get((t, j, kk))
        if not w:
            continue
        ax0, ay0, az0, ax1, ay1, az1 = w
        va = p2
        vb = p1
        vc = (p1[0] + ax0 * size * PX, p1[1] + ay0 * size * PX)
        vd = (p2[0] + ax1 * size * PX, p2[1] + ay1 * size * PX)
        CB.blit_tri(canvas, va, vb, vc)
        CB.blit_tri(canvas, va, vc, vd)


def draw_ewing(canvas, sc, t, j, p1, p2, size):
    if size <= 0.001:
        return
    w = sc.shape['K'].get((t, j, 0))
    if not w:
        return
    ax0, ay0, az0, ax1, ay1, az1 = w
    va = p1
    vb = p2
    vc = (p1[0] + ax0 * size * PX, p1[1] + ay0 * size * PX)
    vd = (p2[0] + ax1 * size * PX, p2[1] + ay1 * size * PX)
    CB.blit_tri(canvas, va, vb, vc)
    CB.blit_tri(canvas, va, vc, vd)


def draw_lasers(canvas, f):
    for ls in f['lasers']:
        sx, sy = Scene.to_screen(ls['x'], ls['y'])
        h = (ls['color'] // 32) % 8
        cell = 'laser_t%d_h%d' % (ls['type'], h)
        if cell in CB.cells:
            CB.blit(canvas, cell, sx, sy)


def draw_frags(canvas, f):
    """frag.c: drawRollLine —— 以 (x,y) 为中心、绕 Z 转 d1、长 2*width 的线段"""
    for fr in f['frags']:
        sx, sy = Scene.to_screen(fr['x'] * RATIO, fr['y'] * RATIO, fr['z'])
        th = math.radians(fr['d1'] * 360.0 / 1024.0)
        w = fr['width'] * PX
        dx, dy = math.sin(th) * w, -math.cos(th) * w
        CB.blit_line(canvas, (sx - dx, sy - dy), (sx + dx, sy + dy),
                     cell='line_unit')
        # 颜色叠加（blit_line 用固定 cell，这里再补一层颜色）
        r, g, b = fr['rgb']
        x0 = max(int(sx - abs(dx)) - 1, 0)
        x1 = min(int(sx + abs(dx)) + 2, canvas.shape[1])
        y0 = max(int(sy - abs(dy)) - 1, 0)
        y1 = min(int(sy + abs(dy)) + 2, canvas.shape[0])
        if x1 > x0 and y1 > y0:
            sub = canvas[y0:y1, x0:x1]
            sub[:, :] = np.minimum(sub[:, :] + np.array([r, g, b], np.float32) * 0.25, 255)


def draw_player(canvas, f):
    if 'player' not in f:
        return
    pl = f['player']
    sx, sy = Scene.to_screen(pl['x'], pl['y'])
    ic = pl['invCnt'] & 31
    inv = 1 if (0 < ic < 16) else 0
    if inv:
        CB.blit(canvas, 'ship_inv', sx, sy)
    else:
        phase = int(pl['d'] / 11.25) % 4
        CB.blit(canvas, 'ship_r%d' % phase, sx, sy)


# screen.c: drawShape 里每种弹型的旋转源不同（bake 时是 d=0/cnt=0）
#   t0/t2/t5 -> d（调用方给的位移方向）
#   t1/t3/t4/t6 -> cnt*K & 1023（自旋）
BULLET_SPIN_K = {1: 23, 3: 37, 4: 53, 6: 13}


def bullet_rot(bl):
    k = BULLET_SPIN_K.get(bl['shape'])
    if k is None:
        return bl['d'] * 360.0 / 1024.0
    return ((bl['cnt'] * k) & 1023) * 360.0 / 1024.0


def draw_bullets(canvas, f):
    for bl in f['bullets']:
        sx, sy = Scene.to_screen(bl['x'], bl['y'])
        if not (-40 <= sx <= 680 and -40 <= sy <= 520):
            continue
        cell = 'bullet_t%d_c%d' % (bl['shape'], bl['color'] % 4)
        if cell not in CB.cells:
            continue
        CB.blit(canvas, cell, sx, sy, rot=bullet_rot(bl),
                scale=bl['size'] / NOMINAL_BULLET)


def draw_ui(canvas, f, sc):
    """boss.cc: drawBossState 的血条（数字略）"""
    state = f['state']
    if state >= DESTROIED:
        return
    if state == CREATING:
        wd = f['shield'] * 300 // BOSS_SHIELD_MAX * (BOSS_PATTERN_CHANGE_CNT - f['stateCnt']) // BOSS_PATTERN_CHANGE_CNT
    else:
        wd = f['shield'] * 300 // BOSS_SHIELD_MAX
    if wd > 0:
        # drawBox(180+wd/2, 24, wd/2, 6, 240,240,210)
        x0 = 180
        x1 = min(180 + wd, canvas.shape[1])
        if x1 > x0:
            canvas[24:30, x0:x1] = np.maximum(canvas[24:30, x0:x1],
                                              np.array([240, 240, 210], np.float32) * 0.9)


# ---------------- 游戏壳（rr.c 的 TITLE / STAGE_CLEAR / GAMEOVER） ----------------
STG_BOX_SIZE = 21
STG_BOX_NUM = 45
MODE_STR = ['NORMAL MODE', 'PSY MODE', 'IKA MODE', 'GW MODE']
MODE_X = [270, 330, 330, 350]
MODE_INI = ['N', 'P', 'I', 'G']

_font_cache = {}


def get_font(size):
    if size not in _font_cache:
        f = None
        for name in ('consola.ttf', 'DejaVuSansMono.ttf', 'arial.ttf'):
            try:
                f = ImageFont.truetype(name, size)
                break
            except Exception:
                continue
        if f is None:
            try:
                f = ImageFont.load_default()
            except Exception:
                f = None
        _font_cache[size] = f
    return _font_cache[size]


def text_at(canvas, s, x, y, size, rgb):
    f = get_font(size)
    if f is None:
        return
    img = Image.fromarray(canvas.astype(np.uint8))
    d = ImageDraw.Draw(img)
    d.text((x, y), s, fill=tuple(int(v) for v in rgb), font=f)
    canvas[:, :] = np.asarray(img, dtype=np.float32)


def draw_box(canvas, cx, cy, hw, hh, rgb, a=1.0):
    x0 = max(int(cx - hw), 0); x1 = min(int(cx + hw) + 1, canvas.shape[1])
    y0 = max(int(cy - hh), 0); y1 = min(int(cy + hh) + 1, canvas.shape[0])
    if x1 <= x0 or y1 <= y0:
        return
    sub = canvas[y0:y1, x0:x1]
    sub[:, :] = np.maximum(sub[:, :], np.array(rgb, np.float32) * a)


def stage_label(stg):
    """attractmanager.c: makeStageStr"""
    c0 = '0' if stg >= 36 else chr(ord('1') + stg // 4)
    c1 = chr(ord('A') + stg % 4) if stg % 4 < 3 else 'R'
    return c0 + c1


def draw_title(canvas, sh):
    """attractmanager.c: drawTitle —— 45 格网格（4 MODE + 40 STAGE + QUIT）"""
    slc = sh['slc']
    for i in range(-4, 41):
        idx = i + 4
        sx = 180 + (idx % 4) * STG_BOX_SIZE * 1.2
        sy = 172 + (idx // 4) * STG_BOX_SIZE * 1.2
        if i < 0:
            r, g, b = (100, 100, 240) if 4 + i == sh['mode'] else (150, 150, 200)
        elif i < 40 and (sh['clears'][i // 4] >> (i % 4)) & 1:
            r, g, b = (240, 180, 180)
        else:
            r, g, b = (210, 210, 240)
        if i == slc:
            sz = STG_BOX_SIZE * 3 // 2
            if sh['titleCnt'] < 16:
                sz = sz * sh['titleCnt'] // 16
            draw_box(canvas, sx, sy, sz, sz, (r, g, b), 0.55)
            if i < 0:
                md = 4 + i
                text_at(canvas, MODE_STR[md], MODE_X[md], 133, 12, (150, 150, 200))
                text_at(canvas, MODE_INI[md], sx - 6, sy - 8, 16, (150, 150, 240))
            elif i < 40:
                text_at(canvas, stage_label(i), sx - 9, sy - 8, 16, (210, 210, 240))
                text_at(canvas, 'STAGE', 330, 133, 12, (210, 210, 240))
                text_at(canvas, stage_label(i), 445, 133, 12, (210, 210, 240))
            else:
                text_at(canvas, 'Q', sx - 6, sy - 8, 16, (210, 210, 240))
        else:
            draw_box(canvas, sx, sy, STG_BOX_SIZE / 2, STG_BOX_SIZE / 2,
                     (r * 2 // 3, g * 2 // 3, b * 2 // 3), 0.35)


def draw_result(canvas, sh):
    txt = 'STAGE CLEAR' if sh['status'] == 3 else 'GAME OVER'
    rgb = (210, 240, 210) if sh['status'] == 3 else (240, 160, 160)
    draw_box(canvas, 320, 272, 150, 4, (200, 200, 220), 0.5)
    text_at(canvas, txt, 240, 250, 24, rgb)
    text_at(canvas, 'SCORE %d' % sh['score'], 250, 290, 16, (220, 220, 240))


def draw_shell(canvas, f, sc):
    sh = f.get('shell')
    if not sh:
        return
    if sh['status'] == 0:
        draw_title(canvas, sh)
        if sc.stage_info:
            text_at(canvas, 'STAGE %s  RANK %.2f' % (
                stage_label(sc.stage_info['stage']), sc.stage_info['rank']),
                200, 440, 14, (180, 180, 220))
    elif sh['status'] in (2, 3):
        draw_result(canvas, sh)


def render(sc, tick, out_path):
    f = sc.frames[tick]
    canvas = CB.newcanvas()
    CB.draw_background(canvas, CB.init_background(0), frames=tick)
    bx, by = Scene.to_screen(f['bx'], f['by'])
    draw_boss(canvas, sc, f, bx, by)
    draw_lasers(canvas, f)
    draw_frags(canvas, f)
    draw_player(canvas, f)
    draw_bullets(canvas, f)
    draw_ui(canvas, f, sc)
    draw_shell(canvas, f, sc)
    Image.fromarray(canvas.astype(np.uint8)).save(out_path)
    return out_path


def main():
    argv = sys.argv[1:]
    frames_arg = None
    pos = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--frames':
            frames_arg = argv[i + 1] if i + 1 < len(argv) else None
            i += 2
            continue
        if a.startswith('--frames='):
            frames_arg = a.split('=', 1)[1]
            i += 1
            continue
        pos.append(a)
        i += 1
    if len(pos) < 2:
        print('usage: render_sim.py <scene.txt> <out_prefix> [--frames a,b,c]')
        return 2
    scene_path, prefix = pos[0], pos[1]
    ticks = [int(x) for x in frames_arg.split(',')] if frames_arg else None
    sc = Scene(scene_path)
    if not sc.frames:
        print('no frames in', scene_path)
        return 2
    if ticks is None:
        last = max(sc.frames)
        ticks = sorted({t for t in (60, 100, 130, 200, 300, last) if t in sc.frames})
    for t in ticks:
        out = '%s_%04d.png' % (prefix, t)
        render(sc, t, out)
        f = sc.frames[t]
        print('saved %s  nf=%d state=%d shield=%d bullets=%d lasers=%d frags=%d' % (
            out, f['nf'], f['state'], f['shield'], len(f['bullets']),
            len(f['lasers']), len(f['frags'])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
