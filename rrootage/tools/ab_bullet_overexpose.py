# -*- coding: utf-8 -*-
"""A/B：子弹叠加用 MAX(op6) vs ADD(op4) 的过曝对比。

口径（每帧 640x480 PPM，只统计两版渲染"不同"的像素 = 子弹/发光像素）：
  diff_px      两版像素不同的个数（= 受子弹混合模式影响的像素）
  clip_any     max(R,G,B) == 255 的像素数（任一通道顶到 255 = 叠加溢出）
  clip_white   R=G=B=255 的像素数（纯白核，最刺眼的过曝）
  mean_max     不同像素上 max(R,G,B) 的均值（整体亮度）
  mean_sum     R+G+B 的均值
"""
import sys, os

def read_ppm(p):
    with open(p, 'rb') as f:
        d = f.read()
    # P6\n<w> <h>\n255\n
    parts = []
    i = 0
    while len(parts) < 4:
        while d[i:i+1].isspace():
            i += 1
        if d[i:i+1] == b'#':
            while d[i:i+1] != b'\n':
                i += 1
            continue
        j = i
        while not d[j:j+1].isspace():
            j += 1
        parts.append(d[i:j])
        i = j
    assert parts[0] == b'P6', parts[0]
    w, h = int(parts[1]), int(parts[2])
    i += 1
    return w, h, d[i:i + w*h*3]

def stats(a, b):
    """a = MAX 版像素, b = ADD 版像素。只统计两版不同的像素。

    返回 (diff, clip_a, clip_b, white_a, white_b, over_b, sum_max_a, sum_max_b)
      clip_x  : max(R,G,B)==255（含子弹自身的高光核）
      white_x : R=G=B=255（纯白核，最刺眼）
      over_b  : ADD 侧 max==255 而 MAX 侧 max<255 —— 纯粹由叠加求和造成的溢出
                （单个子弹不会到这个亮度，是"叠出来的过曝"）
    """
    n = len(a)
    diff = clip_a = clip_b = white_a = white_b = over_b = 0
    sm_a = sm_b = 0
    for k in range(0, n, 3):
        r1, g1, b1 = a[k], a[k+1], a[k+2]
        r2, g2, b2 = b[k], b[k+1], b[k+2]
        if r1 == r2 and g1 == g2 and b1 == b2:
            continue
        diff += 1
        m1, m2 = max(r1, g1, b1), max(r2, g2, b2)
        if m1 == 255: clip_a += 1
        if m2 == 255: clip_b += 1
        if m1 == 255 and m2 == 255 and (r1 == g1 == b1) and (r2 == g2 == b2): white_a += 1; white_b += 1
        if m1 < 255 and m2 == 255: over_b += 1
        sm_a += m1; sm_b += m2
    return diff, clip_a, clip_b, white_a, white_b, over_b, sm_a, sm_b

dmax = sys.argv[1]; dadd = sys.argv[2]
names = sorted(os.listdir(dmax))
print("%-16s %8s %8s %8s %10s %9s %9s" % ("frame", "diff_px", "clip(M)", "clip(A)", "overADD", "meanmax(M)", "meanmax(A)"))
tm = tover = 0
for nm in names:
    p2 = os.path.join(dadd, nm)
    if not os.path.exists(p2):
        continue
    w1, h1, a = read_ppm(os.path.join(dmax, nm))
    w2, h2, b = read_ppm(p2)
    assert (w1, h1) == (w2, h2)
    dm, cm, ca, wm, wa, ov, sm, sa = stats(a, b)
    print("%-16s %8d %8d %8d %10d %9.1f %9.1f" % (
        nm, dm, cm, ca, ov, (sm/dm if dm else 0), (sa/dm if dm else 0)))
    tm += dm; tover += ov
print("合计: 受影响像素 %d；其中 ADD 侧被叠加求和顶到 255、而 MAX 侧没有的像素 = %d (%.1f%%)"
      % (tm, tover, 100.0*tover/max(tm,1)))
