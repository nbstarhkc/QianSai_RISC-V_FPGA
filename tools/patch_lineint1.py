# -*- coding: utf-8 -*-
"""boss/碎片线段绘制整数化：干掉 emit_line_c 的浮点路径。

实测：stage16 打 boss 时 boss 绘制段 10.3 ms/帧（build 14.1ms 的 71%），爆炸时更高；
每条线走 浮点 emit_cell（4 次除法求逆矩阵 + 逐段浮点 bbox）→ 每段约 2000 周期。

关键观察：线段发射用的矩阵是 **旋转 × 对角缩放** M = R(θ)·diag(1, -k)，它的逆有解析解：
    det = -k，ia = -uy, ib = ux, ic = ux/k, id = uy/k
其中 1/k = D2_PX/L —— 所以整条线只需要 **1 次整数除法**（求 ux,uy）+ 1 次整数开方，
再不需要逐段做 det/除法。子段发射器直接复用 emit_cell_ang 的整数 bbox/u0 公式。
"""
import io

NL = chr(10)
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL

OLD = NL.join([
 'static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)',
 '{',
 '    float dx, dy, L;',
 '    float ux, uy, k;',
 '    int nseg, i;',
 '    g_n_line++;',
 '    if (!c) return;',
])
assert OLD.replace(NL, CR) in s, 'emit_line_c 头'

NEW = NL.join([
 '/* ---- 整数线段发射（替代浮点 emit_cell 路径）----',
 ' * M = R(θ)·diag(1,-k) 的逆有解析解：det = -k, ia = -uy, ib = ux, ic = ux/k, id = uy/k',
 ' * （1/k = D2_PX/L），因此整条线只要 1 次整数除法 + 1 次整数开方，逐段不再做求逆。',
 ' * 端点用 s16.16 像素坐标，保留亚像素精度。*/
 'static void emit_seg_i(const D2Cell* c, int32_t cxf, int32_t cyf,
 '                       int32_t uxf, int32_t uyf, int32_t invkf, int alpha)',
 '{',
 '    int32_t a, b, cc, d, ia, ib, ic, id;',
 '    int ux[4], uy[4], px[4], py[4];',
 '    int i, x0f, y0f, x1f2, y1f2, x0, y0, bw, bh;',
 '    uint32_t dd[20];',
 '    int cx = (cxf + 32768) >> 16, cy = (cyf + 32768) >> 16;',
 '    a  = -uyf;',
 '    b  = mul16(uxf, invkf ? (int32_t)((int64_t)1 << 32) / invkf : 0);   /* ux*k, k = 1/invk */',
 '    cc =  uxf;',
 '    d  = mul16(uyf, invkf ? (int32_t)((int64_t)1 << 32) / invkf : 0);',
 '    ia = -uyf; ib = uxf;',
 '    ic = mul16(uxf, invkf); id = mul16(uyf, invkf);',
 '    ux[0] = -c->ax;           uy[0] = -c->ay;',
 '    ux[1] = c->w - c->ax;     uy[1] = -c->ay;',
 '    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;',
 '    ux[3] = -c->ax;           uy[3] = c->h - c->ay;',
 '    for (i = 0; i < 4; i++) {',
 '        px[i] = cx + ((a * ux[i] + b * uy[i]) >> 16);',
 '        py[i] = cy + ((cc * ux[i] + d * uy[i]) >> 16);',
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
 '    dd[14] = (uint32_t)(int32_t)(ia * (x0 - cx) + ib * (y0 - cy) + (c->ax << 16) + 32768);',
 '    dd[15] = (uint32_t)(int32_t)(ic * (x0 - cx) + id * (y0 - cy) + (c->ay << 16) + 32768);',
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
 '    float dx, dy;',
 '    int nseg, i;',
 '    int32_t x1f, y1f, x2f, y2f, dxf, dyf, lsq, Lf, uxf, uyf, invkf;',
 '    int Lpx;',
 '    g_n_line++;',
 '    if (!c) return;',
])
s = s.replace(OLD.replace(NL, CR), NEW.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok: emit_seg_i + emit_line_c 头部替换')
