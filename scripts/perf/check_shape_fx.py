"""Host A/B: w2s float vs Q16 for d2_shape/laser/ship/shot/star/core."""
import numpy as np

D2 = np.float32(38.6274)
D2FIX = 2531485


def mul16(x, y):
    return (int(x) * int(y)) >> 16


def float_screen(x, y, z):
    x = np.float32(x); y = np.float32(y); z = np.float32(z)
    r = np.float32(1.0) if z == 0 else np.float32(15.0) / (np.float32(15.0) - z)
    sx = np.float32(320.0) + (x * D2) * r
    sy = np.float32(240.0) - (y * D2) * r
    return int(np.float32(sx + (np.float32(-0.5) if sx < 0 else np.float32(0.5)))), \
           int(np.float32(sy + (np.float32(-0.5) if sy < 0 else np.float32(0.5))))


def fixed_screen(x, y, z):
    xq = int(np.float32(x) * np.float32(65536.0))
    yq = int(np.float32(y) * np.float32(65536.0))
    rq = 65536
    if z != 0:
        zq = int(np.float32(z) * np.float32(65536.0))
        den = (15 << 16) - zq
        if den <= 0:
            return None
        rq = int((15 << 32) // den)
    sxq = (320 << 16) + mul16(mul16(xq, D2FIX), rq)
    syq = (240 << 16) - mul16(mul16(yq, D2FIX), rq)
    cx = (sxq + 32768) >> 16 if sxq >= 0 else -(((-sxq) + 32768) >> 16)
    cy = (syq + 32768) >> 16 if syq >= 0 else -(((-syq) + 32768) >> 16)
    return cx, cy


def main():
    rng = np.random.default_rng(20261022)
    n = 500_000
    xs = rng.uniform(-6, 6, n)
    ys = rng.uniform(-6, 6, n)
    zs = rng.uniform(-10, 10, n)
    zs[::3] = 0.0
    bad = 0
    nd = 0
    for i in range(n):
        o = float_screen(xs[i], ys[i], zs[i])
        f = fixed_screen(xs[i], ys[i], zs[i])
        if f is None:
            continue
        for a, b in zip(o, f):
            if abs(b - a) > 1:
                bad += 1
                if bad <= 5:
                    print("BAD", i, a, b)
            elif b != a:
                nd += 1
    print(f"samples={n} pixel_diff1={nd} ({100.0*nd/(2*n):.4f}%) bad>1={bad}")
    print("PASS" if bad == 0 else "FAIL")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
