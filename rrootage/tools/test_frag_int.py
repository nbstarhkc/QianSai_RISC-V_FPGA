# -*- coding: utf-8 -*-
"""碎片整数化的逐位对拍：整数版 vs 原 double/128 位版（在 PC 上跑，PC 的 double 是真 double）。

覆盖：
  qf_ratio(v)      vs (fix_t)((double)v / 10000.0 * 2^48)        v ∈ 大范围含负数
  fix_div256(t)    vs bml_f_div(t, QF(256.0))                    t 随机 64 位范围
  dist_oct(x,y)    vs get_distance_float(x,y)                    整数输入
  ox*sctbl         vs bml_f_mul(ox, (fix_t)sctbl<<48)            ox 随机 Q16.48
"""
import random
import sys

sys.path.insert(0, '.')
FR = 10000.0
TWO48 = 281474976710656.0
M48 = (1 << 48) - 1


def to_fix(d):
    # C 的 (fix_t)(double) 是向零截断
    return int(d) if d >= 0 else -int(-d)


def cy_fix_mul(a, b):
    """rr_fix_mul 的 PC 版语义：Q16.48 乘，round-half-away-from-zero"""
    v = a * b
    if v >= 0:
        return (v + (1 << 47)) // (1 << 48)
    return -((-v + (1 << 47)) // (1 << 48))


def cy_fix_div(a, b):
    if b == 0:
        return 0
    n = a * (1 << 48)
    neg = (n < 0) != (b < 0)
    an = abs(n)
    ab = abs(b)
    q = (an + ab // 2) // ab
    return -q if neg else q


def qf_ratio(v):
    q = int(v / FR)
    r = v - q * FR
    return q * (1 << 48) + int(r * (1 << 48) / FR)


def ref_qf_ratio(v):
    return to_fix(v / FR * TWO48)


def fix_div256(t):
    return ((t + 128) >> 8) if t >= 0 else -(((-t) + 128) >> 8)


def ref_fix_div256(t):
    return cy_fix_div(t, 1 << 56)          # QF(256) = 256 * 2^48


def dist_oct(x, y):
    ax, ay = abs(x), abs(y)
    return (ax + (ay >> 1)) if ax > ay else (ay + (ax >> 1))


def ref_dist(x, y):
    # get_distance_float(float,float) 的浮点版（整数输入时 float 精确）
    import struct
    def f32(v):
        return struct.unpack('f', struct.pack('f', v))[0]
    x, y = f32(x), f32(y)
    if x < 0: x = -x
    if y < 0: y = -y
    r = f32(f32(x) + f32(y / 2)) if x > y else f32(f32(y) + f32(x / 2))
    return int(r)


def mul_sctbl(ox, s):
    """bml_f_mul(ox, s<<48) vs ox*s"""
    return cy_fix_mul(ox, s << 48)


random.seed(12345)
bad = 0
N = 200000
for _ in range(N):
    v = random.choice([
        random.randint(-30000, 30000),
        random.randint(-10**7, 10**7),
        random.randint(-5, 5),
        random.randint(-200000, 200000),
    ])
    if qf_ratio(v) != ref_qf_ratio(v):
        bad += 1
        if bad < 6:
            print('qf_ratio MISMATCH v=%d int=%d ref=%d' % (v, qf_ratio(v), ref_qf_ratio(v)))
print('qf_ratio: %d 例，%d 处不一致' % (N, bad))

bad = 0
for _ in range(N):
    t = random.randint(-(1 << 62), 1 << 62)
    if fix_div256(t) != ref_fix_div256(t):
        bad += 1
        if bad < 6:
            print('fix_div256 MISMATCH t=%d int=%d ref=%d' % (t, fix_div256(t), ref_fix_div256(t)))
print('fix_div256: %d 例，%d 处不一致' % (N, bad))

bad = 0
for _ in range(50000):
    x = random.randint(-4000, 4000)
    y = random.randint(-4000, 4000)
    if dist_oct(x, y) != ref_dist(x, y):
        bad += 1
        if bad < 6:
            print('dist MISMATCH x=%d y=%d int=%d ref=%d' % (x, y, dist_oct(x, y), ref_dist(x, y)))
print('dist_oct: 50000 例，%d 处不一致' % bad)

bad = 0
for _ in range(N):
    ox = random.randint(-(1 << 40), 1 << 40)
    s = random.randint(-256, 256)
    if mul_sctbl(ox, s) != ox * s:
        bad += 1
print('bml_f_mul(ox, s<<48) == ox*s: %d 例，%d 处不一致' % (N, bad))
