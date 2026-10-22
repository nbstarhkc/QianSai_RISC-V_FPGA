"""逐字形核对：浮点字模路径 vs 整数字模路径的矩形是否一致。

旧路径（letter_sim.c 原版）用 float 表 + float 乘法后 (int) 截断；
新路径用 Q16 整数表 + 整数乘除后截断。这里用 numpy float32 复现旧路径
（IEEE-754 binary32，与 C 的 float 同舍入），逐项比较落到的整数矩形。
"""
import re
import struct

def f32(v):
    return struct.unpack('f', struct.pack('f', float(v)))[0]

ROOT = '.'
src = open(ROOT + '/game_center/firmware/rrootage/letterdata_sim.h', encoding='utf-8', errors='replace').read()
intr = open(ROOT + '/game_center/firmware/rrootage/letterdata_int.h', encoding='utf-8', errors='replace').read()

num = r'(-?\d+(?:\.\d+)?)f?'
tups = re.findall(r'\{\s*' + num + r'\s*,\s*' + num + r'\s*,\s*' + num +
                  r'\s*,\s*' + num + r'\s*,\s*' + num + r'\s*\}', src)
old = []
cur = []
for t in tups:
    cur.append(tuple(float(v) for v in t))
    if int(float(t[4])) == 99999:
        cur += [(0., 0., 0., 0., 0.)] * (16 - len(cur))
        old.append(cur[:16]); cur = []
if cur:
    cur += [(0., 0., 0., 0., 0.)] * (16 - len(cur)); old.append(cur[:16])

qrows = re.findall(r'\{\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*\}', intr)
new = [[tuple(int(v) for v in qrows[k * 16 + i]) for i in range(16)] for k in range(len(qrows) // 16)]
assert len(old) == len(new), (len(old), len(new))
print('字形数 %d' % len(old))


def old_rect(g, i, lt, d):
    x = f32(-f32(g[i][0])); y = f32(-f32(g[i][1]))
    deg = int(g[i][4])
    size = f32(f32(g[i][2]) * f32(0.66))
    length = f32(f32(g[i][3]) * f32(0.6))
    if d == 0: x, y = -x, y
    elif d == 1:
        t = x; x, y = -y, -t; deg += 90
    elif d == 2: y = -y; deg += 180
    else:
        t = x; x, y = y, t; deg += 270
    deg %= 180
    X = int(f32(x * f32(lt))); Y = int(f32(y * f32(lt)))
    W = int(f32(size * f32(lt))); H = int(f32(length * f32(lt)))
    return (X, Y, W, H) if (deg <= 45 or deg > 135) else (X, Y, H, W)


def new_rect(g, i, lt, d):
    def lxy(v, s):   # v 是 *100
        n = v * s
        return n // 100 if n >= 0 else -((-n) // 100)
    def lwh(v, s):   # v 是 *10000
        n = v * s
        return n // 10000 if n >= 0 else -((-n) // 10000)
    x = -g[i][0]; y = -g[i][1]; deg = g[i][4]
    size = g[i][2]; length = g[i][3]
    if d == 0: x, y = -x, y
    elif d == 1:
        t = x; x, y = -y, -t; deg += 90
    elif d == 2: y = -y; deg += 180
    else:
        t = x; x, y = y, t; deg += 270
    deg %= 180
    X = lxy(x, lt); Y = lxy(y, lt); W = lwh(size, lt); H = lwh(length, lt)
    return (X, Y, W, H) if (deg <= 45 or deg > 135) else (X, Y, H, W)


bad = {}
total = 0
for gi in range(len(old)):
    for i in range(16):
        if int(old[gi][i][4]) > 99990:
            break
        for lt in range(2, 21):
            for d in range(4):
                total += 1
                a = old_rect(old[gi], i, lt, d)
                b = new_rect(new[gi], i, lt, d)
                if a != b:
                    bad.setdefault((gi, i), []).append((lt, d, a, b))
print('比较 %d 组（字形×笔画×ltSize×方向）' % total)
print('不一致的（字形,笔画）组数: %d' % len(bad))
for k, v in list(bad.items())[:12]:
    print('  glyph %d stroke %d: %d 例，例如 lt=%d d=%d 旧%s 新%s' %
          (k[0], k[1], len(v), v[0][0], v[0][1], v[0][2], v[0][3]))
