# -*- coding: utf-8 -*-
"""d2_square（boss 翼板）整数化：它现在直接调浮点 emit_cell，每个三角 2 次浮点除法。

实测 stage16 打 boss 时 boss 绘制段 10.3-10.5 ms/帧（build 段的 71%），而翼板是它的
主体：每个 wing 4 个四边形 = 8 次浮点 emit_cell（每次内部还有 det + 4 次除法）。

新增 emit_tri_i：通用 2x2 仿射（三角形映射）的整数版，
    M = [[ax,bx],[ay,by]]，detf = (ax*by - bx*ay)>>16（s16.16）
    inv_det = (1<<32)/detf（唯一一次除法）
    ia = by*inv_det, ib = -bx*inv_det, ic = -ay*inv_det, id = ax*inv_det  （都是 mul16）
u0/v0 与 bbox 同 emit_seg_i/emit_cell_ang 的写法。
"""
import io

NL = chr(10)
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def L(*xs):
    return NL.join(xs)


HELPER = L(
    '/* ---- 整数三角形发射（通用 2x2 仿射）----',
    ' * 用于 d2_square（boss 翼板）：逆矩阵只需 1 次除法（1/det）+ 4 次 mul16。*/',
    'static void emit_tri_i(const D2Cell* c, int32_t x0f, int32_t y0f,',
    '                       int32_t axf, int32_t ayf, int32_t bxf, int32_t byf, int alpha)',
    '{',
    '    int32_t detf, inv_det, ia, ib, ic, id;',
    '    int ux[4], uy[4], px[4], py[4];',
    '    int i, bx0, by0, bx1, by1, x0, y0, bw, bh;',
    '    uint32_t dd[20];',
    '    int x0i = (int)((x0f + 32768) >> 16), y0i = (int)((y0f + 32768) >> 16);',
    '    detf = (int32_t)(((int64_t)axf * byf - (int64_t)bxf * ayf) >> 16);',
    '    if (detf == 0) return;',
    '    inv_det = (int32_t)(((int64_t)1 << 32) / detf);',
    '    ia =  mul16(byf, inv_det);',
    '    ib = -mul16(bxf, inv_det);',
    '    ic = -mul16(ayf, inv_det);',
    '    id =  mul16(axf, inv_det);',
    '    ux[0] = -c->ax;           uy[0] = -c->ay;',
    '    ux[1] = c->w - c->ax;     uy[1] = -c->ay;',
    '    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;',
    '    ux[3] = -c->ax;           uy[3] = c->h - c->ay;',
    '    for (i = 0; i < 4; i++) {',
    '        px[i] = x0i + (int)(((int64_t)axf * ux[i] + (int64_t)bxf * uy[i]) >> 16);',
    '        py[i] = y0i + (int)(((int64_t)ayf * ux[i] + (int64_t)byf * uy[i]) >> 16);',
    '    }',
    '    bx0 = bx1 = px[0]; by0 = by1 = py[0];',
    '    for (i = 1; i < 4; i++) {',
    '        if (px[i] < bx0) bx0 = px[i];  if (px[i] > bx1) bx1 = px[i];',
    '        if (py[i] < by0) by0 = py[i];  if (py[i] > by1) by1 = py[i];',
    '    }',
    '    x0 = bx0 - 1; y0 = by0 - 1; bw = bx1 + 2 - x0; bh = by1 + 2 - y0;',
    '    if (x0 < 0) { bw += x0; x0 = 0; }',
    '    if (y0 < 0) { bh += y0; y0 = 0; }',
    '    if (x0 + bw > FB_W) bw = FB_W - x0;',
    '    if (y0 + bh > FB_H) bh = FB_H - y0;',
    '    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;',
    '    g_n_ec++;',
    '    memset(dd, 0, sizeof(dd));',
    '    dd[0] = BL2_AFFINE;',
    '    dd[1] = c->addr;',
    '    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;',
    '    dd[3] = (uint32_t)bw; dd[4] = (uint32_t)bh;',
    '    dd[5] = (uint32_t)c->w * 4u; dd[6] = FB_STRIDE;',
    '    dd[9] = (uint32_t)alpha;',
    '    dd[10] = (uint32_t)ia; dd[11] = (uint32_t)ib;',
    '    dd[12] = (uint32_t)ic; dd[13] = (uint32_t)id;',
    '    dd[14] = (uint32_t)(int32_t)((int64_t)ia * (x0 - x0i) + (int64_t)ib * (y0 - y0i) + ((int32_t)c->ax << 16) + 32768);',
    '    dd[15] = (uint32_t)(int32_t)((int64_t)ic * (x0 - x0i) + (int64_t)id * (y0 - y0i) + ((int32_t)c->ay << 16) + 32768);',
    '    dd[16] = (uint32_t)c->w; dd[17] = (uint32_t)c->h;',
    '    dd[18] = (uint32_t)AF_ADD;',
    '    dd[19] = 8;',
    '    push_cmd(dd);',
    '    d2_stats.cmds++;',
    '    d2_stats.cmds_affine++;',
    '    d2_stats.px_bbox += (long)bw * bh;',
    '}',
    '',
)

OLD = L(
    '    for (i = 0; i < 2; i++) {',
    '        float ax = (vx[i + 1] - vx[0]) / D2_PX, ay = (vy[i + 1] - vy[0]) / D2_PX;',
    '        float bx = (vx[i + 2] - vx[0]) / D2_PX, by = (vy[i + 2] - vy[0]) / D2_PX;',
    '        /* 原版 screen.c drawSquare: glColor4ub(r,g,b,64) —— 填充只有 25% alpha。',
    '         * 这里原来给 255，实物上亮了 4 倍。 */',
    '        emit_cell(tri, vx[0], vy[0], ax, bx, ay, by, 64, AF_ADD, -1);',
    '    }',
)
NEW = L(
    '    {   /* 整数路径：1/D2_PX 用预先算好的定点倒数，逆矩阵 1 次除法（见 emit_tri_i）*/',
    '        int32_t x0f = (int32_t)(vx[0] * 65536.0f), y0f = (int32_t)(vy[0] * 65536.0f);',
    '        for (i = 0; i < 2; i++) {',
    '            int32_t axf = mul16((int32_t)((vx[i + 1] - vx[0]) * 65536.0f), g_inv_dpx);',
    '            int32_t ayf = mul16((int32_t)((vy[i + 1] - vy[0]) * 65536.0f), g_inv_dpx);',
    '            int32_t bxf = mul16((int32_t)((vx[i + 2] - vx[0]) * 65536.0f), g_inv_dpx);',
    '            int32_t byf = mul16((int32_t)((vy[i + 2] - vy[0]) * 65536.0f), g_inv_dpx);',
    '            /* 原版 screen.c drawSquare: glColor4ub(r,g,b,64) —— 填充只有 25% alpha。',
    '             * 这里原来给 255，实物上亮了 4 倍。 */',
    '            emit_tri_i(tri, x0f, y0f, axf, ayf, bxf, byf, 64);',
    '        }',
    '    }',
)

# 1) 插入 helper（放在 d2_square 之前）+ 常量 g_inv_dpx
anchor = 'void d2_square(float x1, float y1, float z1, float x2, float y2, float z2,'
assert anchor in s, 'd2_square'
s = s.replace(anchor, HELPER.replace(NL, CR) + anchor, 1)

# 2) g_inv_dpx 定义（1/D2_PX 的 s16.16；d2_init 里算）
anchor2 = 'static const D2Cell* g_ship_inv_c;'
assert anchor2 in s, 'cells decl'
s = s.replace(anchor2, anchor2 + CR + NL + 'static int32_t g_inv_dpx;   /* (1/D2_PX) 的 s16.16，d2_cache_cells 里算 */', 1)

anchor3 = '    for (i = 0; i < 1024; i++) {           /* 一次性开销，之后热路径不再碰三角函数 */'
assert anchor3 in s, 'init'
s = s.replace(anchor3,
              '    g_inv_dpx = (int32_t)(65536.0f / D2_PX * 65536.0f + 0.5f);' + CR + anchor3, 1)

# 3) 替换 d2_square 的发射循环
assert OLD.replace(NL, CR) in s, 'square loop'
s = s.replace(OLD.replace(NL, CR), NEW.replace(NL, CR), 1)

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
