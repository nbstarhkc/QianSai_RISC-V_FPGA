# -*- coding: utf-8 -*-
"""线段发射整数化（第二版）：新增 emit_seg_i，并把 emit_line_c 的浮点几何换成整数。

数学：线段矩阵 M = R(θ)·diag(1,-k)，k = L/D2_PX；逆有解析解
      det = -k, ia = -uy, ib = ux, ic = ux/k, id = uy/k
所以整条线只要 1 次整数开方 + 3 次整数除法（ux, uy 共用一次归一化；k 与 1/k 各一次），
逐段发射不再做 det/除法/浮点 bbox —— 实测每段浮点路径约 2000 周期。
"""
import io

NL = chr(10)
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def L(*xs):
    return NL.join(xs)


HELPER = L(
    '/* ---- 整数线段发射：替代浮点 emit_cell 路径 ----',
    ' * 线段矩阵 M = R(theta)*diag(1,-k)（k = L/D2_PX）的逆有解析解：',
    ' *   det = -k, ia = -uy, ib = ux, ic = ux/k, id = uy/k',
    ' * 因此整条线只要 1 次整数开方 + 3 次整数除法，逐段不再做求逆与浮点 bbox。',
    ' * 端点/中点用 s16.16 像素坐标，保留亚像素精度；u0/v0 与 emit_cell_ang 同式。*/',
    'static void emit_seg_i(const D2Cell* c, int32_t cxf, int32_t cyf,',
    '                       int32_t uxf, int32_t uyf, int32_t kf, int32_t invkf, int alpha)',
    '{',
    '    int32_t a, b, cc, d, ia, ib, ic, id;',
    '    int ux[4], uy[4], px[4], py[4];',
    '    int i, x0f, y0f, x1f2, y1f2, x0, y0, bw, bh;',
    '    uint32_t dd[20];',
    '    int cx = (int)((cxf + 32768) >> 16), cy = (int)((cyf + 32768) >> 16);',
    '    a  = -uyf;',
    '    b  = mul16(uxf, kf);',
    '    cc =  uxf;',
    '    d  = mul16(uyf, kf);',
    '    ia = -uyf; ib = uxf;',
    '    ic = mul16(uxf, invkf); id = mul16(uyf, invkf);',
    '    ux[0] = -c->ax;           uy[0] = -c->ay;',
    '    ux[1] = c->w - c->ax;     uy[1] = -c->ay;',
    '    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;',
    '    ux[3] = -c->ax;           uy[3] = c->h - c->ay;',
    '    for (i = 0; i < 4; i++) {',
    '        px[i] = cx + (int)(((int64_t)a * ux[i] + (int64_t)b * uy[i]) >> 16);',
    '        py[i] = cy + (int)(((int64_t)cc * ux[i] + (int64_t)d * uy[i]) >> 16);',
    '    }',
    '    x0f = x1f2 = px[0]; y0f = y1f2 = py[0];',
    '    for (i = 1; i < 4; i++) {',
    '        if (px[i] < x0f) x0f = px[i];  if (px[i] > x1f2) x1f2 = px[i];',
    '        if (py[i] < y0f) y0f = py[i];  if (py[i] > y1f2) y1f2 = py[i];',
    '    }',
    '    x0 = x0f - 1; y0 = y0f - 1; bw = x1f2 + 2 - x0; bh = y1f2 + 2 - y0;',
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
    '    dd[14] = (uint32_t)(int32_t)((int64_t)ia * (x0 - cx) + (int64_t)ib * (y0 - cy) + ((int32_t)c->ax << 16) + 32768);',
    '    dd[15] = (uint32_t)(int32_t)((int64_t)ic * (x0 - cx) + (int64_t)id * (y0 - cy) + ((int32_t)c->ay << 16) + 32768);',
    '    dd[16] = (uint32_t)c->w; dd[17] = (uint32_t)c->h;',
    '    dd[18] = (uint32_t)AF_ADD;',
    '    dd[19] = 8;',
    '    push_cmd(dd);',
    '    d2_stats.cmds++;',
    '    d2_stats.cmds_affine++;',
    '    d2_stats.px_bbox += (long)bw * bh;',
    '}',
    '',
    'static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)',
    '{',
    '    int nseg, i;',
    '    int32_t x1f, y1f, x2f, y2f, dxf, dyf, Lf, uxf, uyf, kf, invkf;',
    '    int Lpx;',
)

OLD_HEAD = L(
    'static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)',
    '{',
    '    float dx, dy, L;',
    '    float ux, uy, k;',
    '    int nseg, i;',
)
assert OLD_HEAD.replace(NL, CR) in s, 'emit_line_c 头'
s = s.replace(OLD_HEAD.replace(NL, CR), HELPER.replace(NL, CR), 1)

OLD_GEOM = L(
    '    dx = x2 - x1; dy = y2 - y1; L = sqrtf(dx * dx + dy * dy);',
    '    if (L < 0.5f) return;',
    '    ux = dx / L; uy = dy / L;',
    '    k = L / D2_PX;                          /* 与整条线同密度：h\' 个 texel -> h\'*k 像素 */',
)
NEW_GEOM = L(
    '    x1f = (int32_t)(x1 * 65536.0f); y1f = (int32_t)(y1 * 65536.0f);',
    '    x2f = (int32_t)(x2 * 65536.0f); y2f = (int32_t)(y2 * 65536.0f);',
    '    dxf = x2f - x1f; dyf = y2f - y1f;',
    '    {',
    '        int64_t ls = (int64_t)dxf * dxf + (int64_t)dyf * dyf;',
    '        Lf = (int32_t)rr_isqrt64((uint64_t)ls);          /* s16.16 长度 */',
    '    }',
    '    if (Lf < 32768) return;                              /* < 0.5 px：与原 L<0.5 同义 */',
    '    Lpx = (int)(Lf >> 16);',
    '    {   /* ux,uy = d/L；k = L/D2_PX；invk = D2_PX/L —— 整条线只做 3 次整数除法 */',
    '        int32_t dpf = (int32_t)(D2_PX * 65536.0f);',
    '        uxf = (int32_t)(((int64_t)dxf << 16) / Lf);',
    '        uyf = (int32_t)(((int64_t)dyf << 16) / Lf);',
    '        kf = (int32_t)(((int64_t)Lf << 16) / dpf);',
    '        invkf = (int32_t)(((int64_t)dpf << 16) / Lf);',
    '    }',
)
assert OLD_GEOM.replace(NL, CR) in s, '几何段'
s = s.replace(OLD_GEOM.replace(NL, CR), NEW_GEOM.replace(NL, CR), 1)

OLD_SPLIT = L(
    '    if (getenv("RR_LINE_NOSPLIT")) nseg = 1; else nseg = (int)(L / LINE_SPLIT_PX) + 1;',
)
NEW_SPLIT = L(
    '    if (getenv("RR_LINE_NOSPLIT")) nseg = 1;',
    '    else nseg = (int)((float)Lpx / LINE_SPLIT_PX) + 1;',
)
assert OLD_SPLIT.replace(NL, CR) in s, '分段数'
s = s.replace(OLD_SPLIT.replace(NL, CR), NEW_SPLIT.replace(NL, CR), 1)

OLD_ONE = L(
    '    if (nseg <= 1) {',
    '        float mx = (x1 + x2) * 0.5f, my = (y1 + y2) * 0.5f;',
    '        emit_cell(c, mx, my, -uy, ux * k, ux, uy * k, alpha, AF_ADD, -1);',
    '        return;',
    '    }',
)
NEW_ONE = L(
    '    if (nseg <= 1) {',
    '        emit_seg_i(c, (int32_t)((x1 + x2) * 32768.0f), (int32_t)((y1 + y2) * 32768.0f),',
    '                   uxf, uyf, kf, invkf, alpha);',
    '        return;',
    '    }',
)
assert OLD_ONE.replace(NL, CR) in s, '单段分支'
s = s.replace(OLD_ONE.replace(NL, CR), NEW_ONE.replace(NL, CR), 1)

OLD_TAIL = L(
    '        emit_cell(&sub, (sx1 + sx2) * 0.5f, (sy1 + sy2) * 0.5f,',
    '                  -uy, ux * k, ux, uy * k, alpha, AF_ADD, -1);',
)
NEW_TAIL = L(
    '        emit_seg_i(&sub, (int32_t)((sx1 + sx2) * 32768.0f), (int32_t)((sy1 + sy2) * 32768.0f),',
    '                   uxf, uyf, kf, invkf, alpha);',
)
assert OLD_TAIL.replace(NL, CR) in s, '分段发射'
s = s.replace(OLD_TAIL.replace(NL, CR), NEW_TAIL.replace(NL, CR), 1)

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
