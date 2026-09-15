# -*- coding: utf-8 -*-
"""分析板端抓下来的原始帧 (640x480, 每像素 4 字节小端 0xAARRGGBB)。

用法:
  python tools/analyze_frame.py <frame.raw> [--png out.png]
                              [--band y0 y1 x0 x1]     # 该区域的亮像素包围盒
                              [--sat]                  # 过曝统计（顶到 255 的像素）
  python tools/analyze_frame.py <a.raw> --diff <b.raw>  # 两帧差异 + 过曝对比
"""
import struct
import sys

W, H = 640, 480


def load(p):
    d = open(p, 'rb').read()
    if len(d) < W * H * 4:
        raise SystemExit('short raw: %d' % len(d))
    return d[:W * H * 4]


def px(d, x, y):
    o = (y * W + x) * 4
    return d[o + 2], d[o + 1], d[o]      # r,g,b (0xAARRGGBB 小端)


def main():
    a = sys.argv[1]
    da = load(a)
    args = sys.argv[2:]
    for i, x in enumerate(args):
        if x == '--png':
            from PIL import Image
            im = Image.new('RGB', (W, H))
            im.putdata([px(da, i % W, i // W) for i in range(W * H)])
            im.save(args[i + 1])
            print('png ->', args[i + 1])
        elif x == '--band':
            y0, y1, x0, x1 = (int(v) for v in args[i + 1:i + 5])
            bx0, bx1, by0, by1, n = 10 ** 9, -1, 10 ** 9, -1, 0
            for y in range(y0, y1):
                for x in range(x0, x1):
                    r, g, b = px(da, x, y)
                    if max(r, g, b) > 60:
                        n += 1
                        bx0 = min(bx0, x); bx1 = max(bx1, x)
                        by0 = min(by0, y); by1 = max(by1, y)
            if n:
                print('band y[%d..%d) x[%d..%d): %d 亮像素, bbox x[%d..%d] y[%d..%d]'
                      % (y0, y1, x0, x1, n, bx0, bx1, by0, by1))
            else:
                print('band y[%d..%d) x[%d..%d): 无亮像素' % (y0, y1, x0, x1))
    # 全帧统计
    sat = 0
    nb = 0
    tot = 0
    for i in range(W * H):
        o = i * 4
        r, g, b = da[o + 2], da[o + 1], da[o]
        m = max(r, g, b)
        tot += m
        if m > 24:
            nb += 1
        if m == 255:
            sat += 1
    print('全帧: 非背景像素 %d (%.2f%%), 顶到255的像素 %d (%.2f%%), 平均亮度 %.2f'
          % (nb, 100.0 * nb / (W * H), sat, 100.0 * sat / (W * H), tot / float(W * H)))
    if '--diff' in args:
        db = load(args[args.index('--diff') + 1])
        ndiff = 0
        over = 0
        sm = sa_ = 0
        for i in range(W * H):
            o = i * 4
            if da[o:o + 4] == db[o:o + 4]:
                continue
            ndiff += 1
            r1, g1, b1 = da[o + 2], da[o + 1], da[o]
            r2, g2, b2 = db[o + 2], db[o + 1], db[o]
            m1, m2 = max(r1, g1, b1), max(r2, g2, b2)
            sm += m1; sa_ += m2
            if m1 < 255 and m2 == 255:
                over += 1
        print('两帧差异 %d 像素；A 均值 %.1f / B 均值 %.1f；B 侧新增过曝 %d (%.1f%%)'
              % (ndiff, sm / max(ndiff, 1), sa_ / max(ndiff, 1), over, 100.0 * over / max(ndiff, 1)))


main()
