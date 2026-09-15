# -*- coding: utf-8 -*-
"""碎片/骨架的斜线段：按包围盒付费太贵（45° 长线包围盒 ≈ L²/2，实测爆发段 6.9M px/帧，
板端 342 ms/帧）。线贴图沿长度方向是均匀的（只有最起点 1 texel 透明端），所以把长线沿
长度切成 k 段分别贴（每段取贴图对应的 v 子矩形，密度不变，视觉无缝），
总包围盒降到约 1/k。纯渲染侧改动，不动游戏逻辑、不用重出位流。"""
import io

CRL = chr(13) + chr(10)
p = 'sim/draw2_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'

old = (
    "static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)" + CR +
    "{" + CR +
    "    float dx = x2 - x1, dy = y2 - y1, L = sqrtf(dx * dx + dy * dy);" + CR +
    "    float ux, uy, k, mx, my;" + CR +
    "    if (!c || L < 0.5f) return;" + CR +
    "    ux = dx / L; uy = dy / L;" + CR +
    "    k = L / D2_PX;" + CR +
    "    mx = (x1 + x2) * 0.5f; my = (y1 + y2) * 0.5f;" + CR +
    "    /* M 的两列：col0 = 垂直单位向量(保持 1px 线宽)，col1 = 线方向 * k */" + CR +
    "    emit_cell(c, mx, my, -uy, ux * k, ux, uy * k, alpha, AF_ADD, -1);" + CR +
    "}")

new = (
    "/* 长斜线切成 k 段：仿射按包围盒付费，45° 线的包围盒 ≈ L²/2；切 k 段后总面积 ≈ L²/(2k)。" + CR +
    " * 段与段之间沿贴图 v 方向取连续子矩形（密度不变），贴图又是均匀的，所以视觉无缝。" + CR +
    " * 实测：碎片爆发段 6.9M px/帧（板端 342 ms）-> 切段后按 k 线性下降。 */" + CR +
    "#define LINE_SPLIT_PX  48.0f    /* 每段最多这么长（屏幕像素） */" + CR +
    "#define LINE_SPLIT_MAX 16       /* 段数上限，别把命令数撑爆 */" + CR +
    "static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)" + CR +
    "{" + CR +
    "    float dx = x2 - x1, dy = y2 - y1, L = sqrtf(dx * dx + dy * dy);" + CR +
    "    float ux, uy, k;" + CR +
    "    int nseg, i;" + CR +
    "    if (!c || L < 0.5f) return;" + CR +
    "    ux = dx / L; uy = dy / L;" + CR +
    "    k = L / D2_PX;                       /* 与整条线同一密度：h' 个 texel 映射 h'*k 像素 */" + CR +
    "    nseg = (int)(L / LINE_SPLIT_PX) + 1;" + CR +
    "    if (nseg > LINE_SPLIT_MAX) nseg = LINE_SPLIT_MAX;" + CR +
    "    if (nseg <= 1) {" + CR +
    "        float mx = (x1 + x2) * 0.5f, my = (y1 + y2) * 0.5f;" + CR +
    "        emit_cell(c, mx, my, -uy, ux * k, ux, uy * k, alpha, AF_ADD, -1);" + CR +
    "        return;" + CR +
    "    }" + CR +
    "    for (i = 0; i < nseg; i++) {" + CR +
    "        float t0 = (float)i / (float)nseg, t1 = (float)(i + 1) / (float)nseg;" + CR +
    "        int v0 = (int)(t0 * (float)c->h + 0.5f);" + CR +
    "        int v1 = (int)(t1 * (float)c->h + 0.5f);" + CR +
    "        float sx1 = x1 + dx * t0, sy1 = y1 + dy * t0;" + CR +
    "        float sx2 = x1 + dx * t1, sy2 = y1 + dy * t1;" + CR +
    "        D2Cell sub = *c;                 /* 只取沿长度方向的 v 子矩形 */" + CR +
    "        if (v1 - v0 < 1) v1 = v0 + 1;" + CR +
    "        if (v1 > c->h) v1 = c->h;" + CR +
    "        if (v0 >= v1) continue;" + CR +
    "        sub.addr = c->addr + (uint32_t)v0 * (uint32_t)c->w * 4u;" + CR +
    "        sub.ay = c->ay - v0;" + CR +
    "        sub.h = v1 - v0;" + CR +
    "        emit_cell(&sub, (sx1 + sx2) * 0.5f, (sy1 + sy2) * 0.5f," + CR +
    "                  -uy, ux * k, ux, uy * k, alpha, AF_ADD, -1);" + CR +
    "    }" + CR +
    "}")

assert s.count(old) == 1, s.count(old)
s = s.replace(old, new)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('emit_line_c 已加切段')
