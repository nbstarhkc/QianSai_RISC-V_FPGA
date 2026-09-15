# -*- coding: utf-8 -*-
"""统计"子弹密度"口径：场地 x∈[160,480) 内
   colored = 彩色像素（max-min > 30 且 max > 40）——灰白网格/文字不算
   bright  = 亮像素（max > 60）
   cov     = colored / 场地面积
原版帧是 640x480 的窗口客户区，尺度与板端一致（都在原生比例下比）。
用法: python tools/density_stat.py <dir_or_file> [<dir_or_file> ...]
"""
import os
import sys

from PIL import Image

FIELD = (160, 0, 480, 480)


def stat_im(im):
    im = im.convert('RGB')
    px = im.load()
    x0, y0, x1, y1 = FIELD
    colored = bright = 0
    tot = 0
    s = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            r, g, b = px[x, y]
            mx, mn = max(r, g, b), min(r, g, b)
            tot += 1
            s += mx
            if mx > 60:
                bright += 1
            if mx - mn > 30 and mx > 40:
                colored += 1
    return colored, bright, tot, s / float(tot)


def one(p):
    if os.path.isdir(p):
        fs = sorted(f for f in os.listdir(p) if f.lower().endswith('.png'))
        for f in fs:
            c, b, t, m = stat_im(Image.open(os.path.join(p, f)))
            print('%-28s 彩色 %6d (%.2f%%)  亮 %6d  场地均亮 %5.1f'
                  % (f, c, 100.0 * c / t, b, m))
    else:
        c, b, t, m = stat_im(Image.open(p))
        print('%-28s 彩色 %6d (%.2f%%)  亮 %6d  场地均亮 %5.1f'
              % (os.path.basename(p), c, 100.0 * c / t, b, m))


for a in sys.argv[1:]:
    one(a)
