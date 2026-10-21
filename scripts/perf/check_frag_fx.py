"""Host A/B: d2_frag old float path vs new Q16 path.

Old: sx = 320 + x*D2_PX*ratio (float32), ex = d2_sinf(ang)*wpx (float32),
     endpoints = sx +- ex, then emit_line_c casts endpoints with (int)(v*65536.f).
New: sxq = (320<<16) + mul16(mul16(x_q16, D2_PX_FIX), ratio_q16),
     exq = mul16(d2_sinf_q(ang), wpxq); endpoints in Q16 directly.

Acceptance: the screen-pixel endpoint (>>16) differs by at most 1 px; report
the Q16-level differences so the bbox's +-1 is understood.
"""
import math
import numpy as np

D2 = np.float32(38.6274)
D2FIX = 2531485
N = 256
_cos = [np.float32(math.cos(2.0 * math.pi * i / 1024.0)) for i in range(N)]
_sin = [np.float32(math.sin(2.0 * math.pi * i / 1024.0)) for i in range(N)]
_cosq = []
_sinq = []
for i in range(N):
    cv = math.cos(2.0 * math.pi * i / 1024.0)
    sv = math.sin(2.0 * math.pi * i / 1024.0)
    _cosq.append(int(cv * 65536.0 + (-0.5 if cv < 0 else 0.5)))
    _sinq.append(int(sv * 65536.0 + (-0.5 if sv < 0 else 0.5)))


def d2_sinf(a):
    i = a & 255
    q = (a >> 8) & 3
    v = _sin[i] if (q & 1) else _cos[i]
    return -v if q in (2, 3) else v


def d2_cosf(a):
    i = a & 255
    q = (a >> 8) & 3
    v = _sin[i] if (q & 1) else _cos[i]
    return -v if q in (1, 2) else v


def d2_sinf_q(a):
    i = a & 255
    q = (a >> 8) & 3
    v = _sinq[i] if (q & 1) else _cosq[i]
    return -v if q in (2, 3) else v


def d2_cosi(a):
    i = a & 255
    q = (a >> 8) & 3
    v = _sinq[i] if (q & 1) else _cosq[i]
    return -v if q in (1, 2) else v


def mul16(x, y):
    return (int(x) * int(y)) >> 16


def old_xy(x, y, z, width, ang):
    x = np.float32(x); y = np.float32(y); z = np.float32(z)
    w = np.float32(width)
    r = np.float32(1.0)
    if z != 0:
        r = np.float32(15.0) / (np.float32(15.0) - z)
    sx = np.float32(320.0) + (x * D2) * r
    sy = np.float32(240.0) - (y * D2) * r
    wpx = w * D2
    ex = d2_sinf(ang) * wpx
    ey = -d2_cosf(ang) * wpx
    x1 = sx - ex; x2 = sx + ex
    y1 = sy - ey; y2 = sy + ey
    def f2i(v):
        return int(np.float32(v * np.float32(65536.0)))
    return f2i(x1), f2i(y1), f2i(x2), f2i(y2)


def new_xy(x, y, z, width, ang):
    xq = int(np.float32(x) * np.float32(65536.0))
    yq = int(np.float32(y) * np.float32(65536.0))
    rq = 65536
    if z != 0:
        zq = int(np.float32(z) * np.float32(65536.0))
        den = (15 << 16) - zq
        if den <= 0:
            return None
        rq = int((15 << 32) // den) if (15 << 32) >= 0 and den > 0 else 0
    sxq = (320 << 16) + mul16(mul16(xq, D2FIX), rq)
    syq = (240 << 16) - mul16(mul16(yq, D2FIX), rq)
    wpxq = mul16(int(np.float32(width) * np.float32(65536.0)), D2FIX)
    exq = mul16(d2_sinf_q(ang), wpxq)
    eyq = -mul16(d2_cosi(ang), wpxq)
    return sxq - exq, syq - eyq, sxq + exq, syq + eyq


def main():
    rng = np.random.default_rng(20261022)
    n = 500_000
    xs = rng.uniform(-10, 10, n)
    ys = rng.uniform(-10, 10, n)
    zs = rng.uniform(-10, 10, n)
    zs[::3] = 0.0
    ws = rng.uniform(0.01, 2.0, n)
    angs = rng.integers(0, 1024, n)
    bad = 0
    qmax = 0
    px1 = 0
    for i in range(n):
        o = old_xy(xs[i], ys[i], zs[i], ws[i], int(angs[i]))
        nn = new_xy(xs[i], ys[i], zs[i], ws[i], int(angs[i]))
        if nn is None:
            continue
        for a, b in zip(o, nn):
            d = b - a
            qmax = max(qmax, abs(d))
            # screen-pixel endpoints (C >>16 on int32)
            if (b >> 16) != (a >> 16):
                px1 += 1
            if abs((b >> 16) - (a >> 16)) > 1:
                bad += 1
                if bad <= 5:
                    print("BAD", i, a, b, d)
    print(f"samples={n} q16_max|d|={qmax} pixel_endpoint_mismatch={px1} "
          f"({100.0*px1/(4*n):.4f}% of endpoints) bad={bad}")
    print("PASS" if bad == 0 else "FAIL")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
