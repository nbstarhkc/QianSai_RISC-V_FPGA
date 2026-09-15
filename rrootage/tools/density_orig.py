# -*- coding: utf-8 -*-
"""原版全屏抓帧的密度统计（内容区 1440x1080，逻辑 640x480 的 2.25 倍缩放）。

用法: python tools/density_orig.py <dir> <prefix...>
把逻辑场地 x∈[160,480) y∈[0,480) 映射到实际像素后统计：
  colored = 彩色像素（max-min>30 且 max>40）；cov = colored / 场地面积
"""
import os
import sys

from PIL import Image

CW = 1440.0     # 内容宽（1920x1080 下 SDL 保持 4:3 的结果）
CH = 1080.0


def content_box(im):
    px = im.convert('RGB').load()
    w, h = im.size
    xs = [x for x in range(0, w, 4) if any(max(px[x, y]) > 30 for y in range(0, h, 24))]
    ys = [y for y in range(0, h, 4) if any(max(px[x, y]) > 30 for x in range(0, w, 24))]
    return (xs[0], ys[0], xs[-1] + 1, ys[-1] + 1)


def stat(path):
    im = Image.open(path).convert('RGB')
    x0, y0, x1, y1 = content_box(im)
    cw, ch = x1 - x0, y1 - y0
    sx, sy = cw / 640.0, ch / 480.0
    px = im.load()
    fx0, fx1 = x0 + int(160 * sx), x0 + int(480 * sx)
    fy0, fy1 = y0, y0 + int(480 * sy)
    colored = bright = tot = 0
    s = 0
    for y in range(fy0, fy1):
        for x in range(fx0, fx1):
            r, g, b = px[x, y]
            mx, mn = max(r, g, b), min(r, g, b)
            tot += 1
            s += mx
            if mx > 60:
                bright += 1
            if mx - mn > 30 and mx > 40:
                colored += 1
    print('%-24s 内容 %dx%d 场地 %dx%d  彩色 %7d (%.2f%%)  亮 %.1f%%  均亮 %.1f'
          % (os.path.basename(path), cw, ch, fx1 - fx0, fy1 - fy0,
             colored, 100.0 * colored / tot, 100.0 * bright / tot, s / float(tot)))


d = sys.argv[1]
pref = sys.argv[2:]
for p in sorted(os.listdir(d)):
    if not p.endswith('.png'):
        continue
    if pref and not any(p.startswith(q) for q in pref):
        continue
    stat(os.path.join(d, p))
