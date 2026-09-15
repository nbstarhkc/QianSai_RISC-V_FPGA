#!/usr/bin/env python3
"""compose_boss.py — render rRootage's BOSS BODY with our engine's semantics.

Replicates boss.cc's shape generation (createBoss / setBatteryGroupPos /
setBossTree / setBossWing) and draws it the way our hardware would:
  * every skeleton edge  -> ONE affine blit of a 1x1px-wide, 1-unit-long line
                            cell, matrix = rotate(angle) . diag(len, 1px)
                            (keeps the 1px width the original's GL_LINES has)
  * every wing (a general trapezoid in the original's drawSquare) -> TWO affine
                            blits of a unit right-triangle cell. An affine map
                            sends a triangle to a triangle exactly, so the
                            fill is pixel-exact; flat colour means no texture
                            filtering differences.
  * core + 4 rings + diffuse glow -> the already-baked cells.
Randomness: the original seeds MT19937 and the tree differs every play, so a
distribution-faithful RNG is used here (documented deviation; the C port will
lift mt19937int.c verbatim).
Usage: python compose_boss.py <out.png> [seed] [round]
"""
import math, random, sys
import numpy as np
from PIL import Image
sys.path.insert(0, 'tools')
from atlas import load_atlas

PX = 38.6274
FIELD = 10000.0
CANVAS_W, CANVAS_H = 640, 480

cells, order, AW, AH = load_atlas('art2/atlas.bin')

# ---------- RNG (randN(n)=0..n-1, randNS(n)=-n..n, matching rand.c semantics) ----------
R = random.Random(0)
def randN(n):
    return R.randrange(n) if n > 0 else 0
def randNS(n):
    return R.randrange(-n, n+1)


# ---------------- background (background.c) ----------------
# Three planes of a rotated, scrolling wireframe grid drawn with GL_LINES at
# z=-10 (perspective shrinks them to 15/25 = 0.6x), wrapped every cell.
def init_background(case=0):
    if case == 0:
        return [
            dict(xn=8, yn=16, w=3.0, h=2.0, z=-10.0, r=250, g=200, b=20, a=100,
                 d1=0,    mx=0.00, my=0.05, cell='line_bg0'),
            dict(xn=8, yn=16, w=3.0, h=2.0, z=-10.0, r=200, g=150, b=20, a=50,
                 d1=32,   mx=0.04, my=0.05, cell='line_bg1'),
            dict(xn=8, yn=16, w=3.0, h=2.0, z=-10.0, r=200, g=150, b=20, a=50,
                 d1=1024-32, mx=-0.04, my=0.05, cell='line_bg1'),
        ]
    return []

def draw_background(canvas, planes, frames=0):
    for pl in planes:
        ox, oy = 0.0, 0.0
        for _ in range(frames):                    # moveBackground, wrapped
            ox -= pl['mx']
            if ox < 0: ox += pl['w']
            if ox >= pl['w']: ox -= pl['w']
            oy -= pl['my']
            if oy < 0: oy += pl['h']
            if oy >= pl['h']: oy -= pl['h']
        px0 = -pl['w']*pl['xn']/2.0
        py0 = -pl['h']*pl['yn']/2.0
        m = 15.0/(15.0-pl['z'])                    # perspective magnification
        th = math.radians(pl['d1']*360.0/1024.0)
        cs, sn = math.cos(th), math.sin(th)
        def P(wx, wy):
            rx, ry = wx*cs - wy*sn, wx*sn + wy*cs   # glRotatef about the origin
            return (320 + rx*m*PX, 240 - ry*m*PX)
        # vertical lines
        x = px0 + ox
        for lx in range(pl['xn']):
            blit_line(canvas, P(x, py0+oy), P(x, py0+oy+pl['h']*pl['yn']), cell=pl['cell'])
            x += pl['w']
        # horizontal lines
        y = py0 + oy
        for ly in range(pl['yn']):
            blit_line(canvas, P(px0+ox, y), P(px0+ox+pl['w']*pl['xn'], y), cell=pl['cell'])
            y += pl['h']

def newcanvas():
    c = np.zeros((CANVAS_H, CANVAS_W, 3), np.float32)
    c[:, :160] = (2,3,5); c[:, 480:] = (2,3,5); c[:, 160:480] = (5,7,13)
    return c

def blit_affine(canvas, name, T, M, alpha=255):
    """screen = T + M @ (cell_pixel_offset_from_anchor)"""
    c = cells[name]; sp = c['rgba'].astype(np.float32)
    h, w = sp.shape[:2]; ax, ay = c['ax'], c['ay']
    corners = [(-ax,-ay),(w-ax,-ay),(w-ax,h-ay),(-ax,h-ay)]
    pts = [(T[0]+M[0][0]*dx+M[0][1]*dy, T[1]+M[1][0]*dx+M[1][1]*dy) for dx,dy in corners]
    x0 = max(int(min(p[0] for p in pts))-1, 0); x1 = min(int(max(p[0] for p in pts))+2, CANVAS_W)
    y0 = max(int(min(p[1] for p in pts))-1, 0); y1 = min(int(max(p[1] for p in pts))+2, CANVAS_H)
    if x1 <= x0 or y1 <= y0: return
    det = M[0][0]*M[1][1] - M[0][1]*M[1][0]
    if abs(det) < 1e-9: return
    ys, xs = np.mgrid[y0:y1, x0:x1]
    dxs = xs - T[0]; dys = ys - T[1]
    u = ( M[1][1]*dxs - M[0][1]*dys)/det      # cell pixel offset from anchor
    v = (-M[1][0]*dxs + M[0][0]*dys)/det
    pu = u + ax; pv = v + ay
    ok = (pu >= -0.5) & (pu < w+0.5) & (pv >= -0.5) & (pv < h+0.5)
    # NEAREST sampling: the original's GL_LINES are hard 1px edges and our
    # hardware reads the sprite from BRAM without interpolation, so bilinear
    # here would smear angled lines into grey mush (and dim them below full
    # intensity) - the opposite of both the original and the FPGA.
    si = np.clip(np.round(pu).astype(int), 0, w-1)
    sj = np.clip(np.round(pv).astype(int), 0, h-1)
    s = sp[sj, si]
    a = (s[:,:,3:4]*(alpha/255.0)/255.0)*ok[:,:,None]
    canvas[y0:y1, x0:x1] += s[:,:,:3]*a
    np.clip(canvas, 0, 255, out=canvas)

def blit(canvas, name, cx, cy, rot=0.0, scale=1.0, alpha=255):
    t = math.radians(rot); cs, sn = math.cos(t)*scale, math.sin(t)*scale
    blit_affine(canvas, name, (cx,cy), [[cs,-sn],[sn,cs]], alpha)

LINESTATS = []
def blit_line(canvas, p1, p2, dmg=False, cell=None):
    """GL_LINES semantics: constant 1px width, length as projected.
    The baked cell is a 1px-wide line centred on the world origin (its anchor),
    so the affine translation must be the segment MIDPOINT, and only the length
    axis is scaled (scaling the width axis is what made our wires too thick)."""
    dx, dy = p2[0]-p1[0], p2[1]-p1[1]
    L = math.hypot(dx, dy)
    if L < 0.5: return
    mx, my = (p1[0]+p2[0])/2.0, (p1[1]+p2[1])/2.0
    ux, uy = dx/L, dy/L              # unit direction, screen space
    px_, py_ = -uy, ux               # unit perpendicular
    k = L/PX                         # cell holds 1 world unit of length
    LINESTATS.append((L, p1, p2))
    M = [[px_, ux*k], [py_, uy*k]]   # col0: width (1:1 px)  col1: length (x k)
    blit_affine(canvas, cell if cell else ('line_unit_dmg' if dmg else 'line_unit'), (mx, my), M)

def blit_tri(canvas, v0, v1, v2, dmg=False):
    """map the unit right triangle (0,0),(1,0),(0,1) onto screen v0,v1,v2 exactly.
    Cell pixels are PX per world unit, so the matrix columns are in cell pixels."""
    # world->screen linear map: columns = (v1-v0)/1unit, (v2-v0)/1unit
    ax = ((v1[0]-v0[0])/PX, (v1[1]-v0[1])/PX)
    ay = ((v2[0]-v0[0])/PX, (v2[1]-v0[1])/PX)
    M = [[ax[0], ay[0]],[ax[1], ay[1]]]
    blit_affine(canvas, 'tri_unit_dmg' if dmg else 'tri_unit', (v0[0], v0[1]), M)

def proj(x, y, z):
    """world (x,y,z in world units, y up) -> screen px, with the original's
    gluPerspective(45) + camera z=15 magnification"""
    m = 15.0/(15.0-z)
    return (320 + x*m*PX, 240 - y*m*PX)

# ---------- boss shape generation (boss.cc) ----------
def set_battery_group_pos(cx, cy, bn):
    right, left = [], []
    if randN(4) == 0:                                   # circle shape
        r = randN(5000) + 5000
        d = randN(1024)
        for i in range(bn):
            d = (d + 1024//bn) & 1023
            x = cx + ((sctbl[d]*r) >> 8)
            y = cy + ((sctbl[d+256]*r) >> 8)
            right.append((x/FIELD, y/FIELD)); left.append((-x/FIELD, y/FIELD))
    else:                                               # line shape
        r = randN(4000) + 4000
        d = randN(1024)
        ox = (sctbl[d]*r) >> 8; oy = (sctbl[d+256]*r) >> 8
        x = cx - (bn-1)*ox//2; y = cy - (bn-1)*oy//2
        for i in range(bn):
            x += ox; y += oy
            right.append((x/FIELD, y/FIELD)); left.append((-x/FIELD, y/FIELD))
    return right, left

def set_boss_wing(size, num):
    w = []
    for i in range(num):
        pair = []
        for j in range(2):
            pair.append(((randN(size//2)+size//2)/FIELD * (randN(2)*2-1),
                         (randN(size//2)+size//2)/FIELD * (randN(2)*2-1),
                         (randN(size//2)+size//2)/FIELD * (randN(2)*2-1)))
        w.append(pair)
    return w

def set_boss_tree(ex, ey, ewing, cx, cy, tn):
    """returns (nodes, ep, wings, ewings) in world units (left tree; mirror for right)"""
    nodes = [(0.0,0.0,0.0)]
    x = y = 0
    for i in range(tn+1):
        if i > 0:
            x += cx; y += cy
            nodes.append(((x+randNS(2000))/FIELD, (y+randNS(2000))/FIELD, randNS(3000)/FIELD))
    wings = [set_boss_wing(10000, 2) for _ in range(len(nodes))]
    return nodes, ex, wings, ewing

# sctbl (degutil.c) for the battery layout
sctbl = [int(math.sin(i*(6.28/1024))*256) for i in range(1024+256)]


def wing_size_after_creating(posNum):
    """boss.cc: wing[j].size is only ever assigned while crBpn == bpn during
    CREATING, so it freezes at crBpl(stateCnt_low)/255. Reproduced exactly.
      crBpn == bpn  <=>  (bpn+1)*(99-stateCnt)//100 == bpn
      crBpl = 255 - (stateCnt % (100//(bpn+1)) * 256) // (100//(bpn+1))
    """
    bpn = posNum - 1
    if bpn < 1: return 0.0
    s = 99 - -(-100*bpn//(bpn+1))          # smallest stateCnt with crBpn == bpn
    per = 100//(bpn+1)
    crBpl = 255 - (s % per * 256)//per
    return crBpl/255.0

def build_boss(seed, rnd):
    """Faithful port of boss.cc createBoss + setBatteryGroupPos + setBossTree +
    setBossWing: every pair of trees is an EXACT mirror pair (right->x = -left->x)."""
    R.seed(seed)
    wx = 18000 + randN(rnd*2000+5000)
    wy = 12000 + randN(rnd*1500+3000)
    left_over = rnd//2+4 + randN(rnd//2+2)
    groups = []
    bgn = 0
    while left_over > 0 and bgn < 5:
        bgn += 1
        lbn = randN(3)+1
        if lbn >= left_over:
            groups.append(left_over); break
        left_over -= lbn
        groups.append(lbn)

    trees = []
    cy = -wy
    for gbn in groups:
        cx = randN(wx*2//3)+wx//3
        cy += wy*3//(bgn+1)
        right, left = set_battery_group_pos(cx, cy, gbn)      # right = +x side
        # --- setBossTree(bg, left=tree[2i], right=tree[2i+1]): randomise ONCE, mirror ---
        tn = 2 + randN(3)                                    # TREE_MAX_LENGTH-2 = 3
        cx2 = int(sum(p[0] for p in right)/gbn*FIELD/2)
        cy2 = int(sum(p[1] for p in right)/gbn*FIELD/2)
        cx2 //= tn; cy2 //= tn
        nodes, x, y = [(0.0,0.0,0.0)], 0, 0
        for i in range(tn+1):
            if i > 0:
                nodes.append(((x+randNS(2000))/FIELD, (y+randNS(2000))/FIELD,
                              randNS(3000)/FIELD))
            x += cx2; y += cy2
        wings = [set_boss_wing(10000, 2) for _ in range(tn+1)]   # 2 wings per node
        ewing = set_boss_wing(5000, 1)                            # 1 wing per endpoint
        # tree 2i (the "+x" tree as generated) and tree 2i+1 (exact mirror)
        wsize = wing_size_after_creating(len(nodes))
        trees.append(dict(nodes=nodes, ep=[(p[0], p[1]) for p in right],
                          wings=wings, ewing=ewing, wsize=wsize))
        def mirror_wing(w):      # w = (offset0, offset1), each a 3-tuple
            return ((-w[0][0], w[0][1], w[0][2]), (-w[1][0], w[1][1], w[1][2]))
        trees.append(dict(
            nodes=[(-p[0], p[1], p[2]) for p in nodes],
            ep=[(p[0], p[1]) for p in left],
            wings=[[mirror_wing(w) for w in wl] for wl in wings],
            ewing=[mirror_wing(w) for w in ewing], wsize=wsize))
    return trees

def draw_boss_body(canvas, bx, by, trees, dmg=False, state='ATTACKING',
                  state_cnt=0):
    """drawBoss() faithfully: during CREATING the skeleton grows segment by
    segment (crBpn) with the front segment truncated by drawLinePart(crBpl),
    and wings appear only once the last node exists (crBpn == bpn)."""
    crBpn = crBpl = 0
    """bx,by = boss centre in SCREEN px (not world)"""
    def to_screen(wx, wy, wz):
        return proj(wx, -wy, wz) if False else (bx + wx*PX*(15.0/(15.0-wz)), by + wy*PX*(15.0/(15.0-wz)))
    # note: tree y is screen-down in the original (y2 = y - bt->y[j+1] with y already flipped),
    # so we add wy directly (already in screen-down units)
    for tr in trees:
        nodes = tr['nodes']
        bpn = len(nodes)-1
        if state == 'CREATING':
            crBpn = (bpn+1)*(100-state_cnt-1)//100
            crBpl = 255 - (state_cnt % max(1, 100//(bpn+1)) * 256)//max(1, 100//(bpn+1))
        for j in range(len(nodes)-1):
            if state == 'CREATING' and j > crBpn: break          # not created yet
            part = (state == 'CREATING' and j == crBpn)          # front segment
            x1,y1,z1 = nodes[j]; x2,y2,z2 = nodes[j+1]
            if part:                                             # drawLinePart
                f = crBpl/256.0
                x2 = x1 + (x2-x1)*f; y2 = y1 + (y2-y1)*f; z2 = z1 + (z2-z1)*f
            p1 = to_screen(x1,y1,z1); p2 = to_screen(x2,y2,z2)
            blit_line(canvas, p1, p2, dmg)
            # wings: drawSquare(x2,y2,z2, x1,y1,z1, x1+d0, x2+d1) -> trapezoid
            # (affine maps a triangle exactly, so fill with two triangles)
            if state == 'CREATING' and crBpn != bpn: continue    # wings wait
            for wg in tr['wings'][j]:
                sz = (crBpl/255.0) if state=='CREATING' else tr['wsize']
                d0, d1 = wg[0], wg[1]
                va = to_screen(x2,y2,z2)
                vb = to_screen(x1,y1,z1)
                vc = to_screen(x1+d0[0]*sz, y1+d0[1]*sz, z1+d0[2]*sz)
                vd = to_screen(x2+d1[0]*sz, y2+d1[1]*sz, z2+d1[2]*sz)
                blit_tri(canvas, va, vb, vc, dmg)
                blit_tri(canvas, va, vc, vd, dmg)
        # endpoints off the last node
        last = nodes[-1]
        for (ex, ey) in tr['ep']:
            p1 = to_screen(last[0], last[1], last[2]); p2 = to_screen(ex, ey, 0.0)
            blit_line(canvas, p1, p2, dmg)
            for wg in tr['ewing']:
                va = to_screen(last[0], last[1], last[2]); vb = p2
                vc = to_screen(last[0]+wg[0][0], last[1]+wg[0][1], last[2]+wg[0][2])
                vd = to_screen(ex+wg[1][0], ey+wg[1][1], wg[1][2])
                blit_tri(canvas, va, vb, vc, dmg); blit_tri(canvas, va, vc, vd, dmg)


def draw_player_laser(canvas, ship_x, ship_y, n=12, base_hue=40):
    """laser.c drawLasers: a stack of 0.41-unit segments above the ship, hue
    walking by LASER_COLOR_SPEED=12 per shot; type = 1 while flying."""
    seg_h = (4096/10000.0)*PX          # LASER_SCREEN_HEIGHT in px
    for k in range(n):
        hue = (base_hue + k*12) & 255
        h = (hue//32) % 8
        blit(canvas, 'laser_t1_h%d' % h, ship_x, ship_y - 20 - k*seg_h)

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'art2/sim_bossbody.png'
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 7
    rnd = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    canvas = newcanvas2() if False else newcanvas()
    bx, by = 320, 82   # original BOSS_INITIAL_Y = -FIELD_HEIGHT_8/3 -> screen y = 240 - 4.096*PX
    trees = build_boss(seed, rnd)
    # background first (original draws it before the field content)
    draw_background(canvas, init_background(0), frames=180)
    print('battery trees:', len(trees), 'nodes:', [len(t['nodes']) for t in trees])
    # The centre glow is a DAMAGE FLASH: the original only draws it when
    # bossShape.diffuse > 0 (set on hit, decaying), and it is TWO star quads
    # (drawStar(1, ...) twice), never the smoke texture. A fresh boss has
    # diffuse == 0, so no glow is drawn in the normal state.
    diffuse = 0.0      # 0 = fresh boss; set >0 to render the hit flash
    if diffuse > 0:
        df = int(255*diffuse)
        blit(canvas, 'star_big', bx, by, rot=23, scale=(df+256)/500.0/2.0, alpha=df)
        blit(canvas, 'star_big', bx, by, rot=101, scale=(df+128)/500.0/2.0, alpha=df)
    draw_player_laser(canvas, 320, 440)      # ship's beam (cells were baked long ago)
    draw_boss_body(canvas, bx, by, trees, dmg=False)
    for i in range(4):
        # original: GL y offsets -0.5,-0.3,-0.1,+0.1 (up-positive) -> screen-down
        # means three rings BELOW the core and one above.
        cy = by + (0.5 - 0.2*i)*PX
        blit(canvas, 'ring_t%d' % ((i*3) % 4), bx, cy, rot=i*37)
    blit(canvas, 'core', bx, by)
    Image.fromarray(canvas.astype(np.uint8)).save(out)
    print('saved', out)
    im = Image.fromarray(canvas.astype(np.uint8))
    im.crop((150, 10, 490, 250)).resize((340*2, 240*2), Image.NEAREST).save(out.replace('.png','_zoom2x.png'))
    print('saved', out.replace('.png','_zoom2x.png'))
    if LINESTATS:
        Ls=[x[0] for x in LINESTATS]
        print('LINES: n=%d total=%.0fpx mean=%.1f max=%.0f'%(len(Ls),sum(Ls),sum(Ls)/len(Ls),max(Ls)))
        Ls.sort(reverse=True)
        print('  longest:', ['%.0f'%v for v in Ls[:8]])
        print('  shortest:', ['%.1f'%v for v in Ls[-5:]])
    # 电池/节点坐标范围
    for i,tr in enumerate(build_boss(seed, rnd)):
        ns=tr['nodes']; eps=tr['ep']
        print('  tree%d nodes=%s ep=%s'%(i, ['(%.2f,%.2f,%.2f)'%n for n in ns],
              ['(%.2f,%.2f)'%e for e in eps]))

if __name__ == '__main__':
    main()
