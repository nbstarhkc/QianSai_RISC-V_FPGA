"""Host A/B: float screen map (sp_make_words) vs Q32 fixed (sp_make_words_fx).

Reproduces the C float path with numpy float32 (same IEEE-754 operations):
  x  = (float)wx / 10000.0f
  sx = 320.0f + x * 38.6274f
  cx = (int)(sx +- 0.5f)        (round half away from zero)
The fixed path is the C code:
  sxq = (320<<16) + ((wx * K_Q32) >> 16)
  cx  = round-half-away(sxq >> 16)

Acceptance: |cx_fixed - cx_float| <= 1 everywhere, and the +-1 cases are a
tiny fraction (only where the float rounding straddles a half-integer).
"""
import numpy as np

K_Q32 = 16590342
D2 = np.float32(38.6274)
RATIO = np.float32(10000.0)


def float_cx(wx: np.ndarray) -> np.ndarray:
    x = wx.astype(np.float32) / RATIO
    sx = np.float32(320.0) + x * D2
    half = np.where(sx < 0, np.float32(-0.5), np.float32(0.5))
    return (sx + half).astype(np.int32)          # C cast truncates toward zero


def float_cy(wy: np.ndarray) -> np.ndarray:
    y = (-wy.astype(np.float32)) / RATIO
    sy = np.float32(240.0) - y * D2
    half = np.where(sy < 0, np.float32(-0.5), np.float32(0.5))
    return (sy + half).astype(np.int32)


def fixed_q(w: np.ndarray, origin: int) -> np.ndarray:
    q = (np.int64(origin) << 16) + ((w.astype(np.int64) * K_Q32) >> 16)
    return np.where(q >= 0, (q + 32768) >> 16, -(((-q) + 32768) >> 16)).astype(np.int32)


def report(name: str, w: np.ndarray, a: np.ndarray, b: np.ndarray) -> int:
    d = b.astype(np.int64) - a.astype(np.int64)
    n1 = int(np.count_nonzero(d != 0))
    mx = int(np.abs(d).max()) if d.size else 0
    idx = np.nonzero(np.abs(d) > 1)[0]
    print(f"{name}: samples={d.size} diff0={d.size-n1} diff!=0={n1} "
          f"({100.0*n1/max(d.size,1):.4f}%) max|d|={mx}")
    if idx.size:
        for k in idx[:5]:
            print("   BAD", int(w[k]), int(a[k]), int(b[k]))
    return mx


def main() -> int:
    # Full field rectangle, coarse grid + boundaries + random.
    xs = np.arange(-40960, 40961, 97, dtype=np.int64)
    ys = np.arange(-61440, 61441, 131, dtype=np.int64)
    gx, gy = np.meshgrid(xs, ys)
    gx = gx.ravel()
    gy = gy.ravel()
    rng = np.random.default_rng(20261021)
    rx = rng.integers(-40960, 40961, 2_000_000, dtype=np.int64)
    ry = rng.integers(-61440, 61441, 2_000_000, dtype=np.int64)
    edges_x = np.array([-40960, -40959, -1, 0, 1, 40959, 40960], dtype=np.int64)
    edges_y = np.array([-61440, -61439, -1, 0, 1, 61439, 61440], dtype=np.int64)

    maxd = 0
    for name, ax, ay in (
        ("grid", gx, gy),
        ("random", rx, ry),
        ("edges", np.repeat(edges_x, edges_y.size), np.tile(edges_y, edges_x.size)),
    ):
        maxd = max(maxd, report(name + "-x", ax, float_cx(ax), fixed_q(ax, 320)))
        maxd = max(maxd, report(name + "-y", ay, float_cy(ay), fixed_q(ay, 240)))

    # Element scene sizes: sc/inv validity and exact float-to-Q16 conversion.
    nominal = np.float32(0.36)
    print("\nelement scale (nominal=0.36):")
    ok = True
    for step in range(2, 17):
        size = np.float32(step * 0.05)
        sc = size / nominal
        sc_fix = int(np.float32(sc * 65536.0))
        inv_fix = int(np.float32(65536.0 / sc))
        valid = not (sc > 8 or sc < -8 or (-0.125 < sc < 0.125))
        if not valid:
            ok = False
        print(f"  size={float(size):.2f} sc={float(sc):.6f} "
              f"sc_fix={sc_fix} inv_fix={inv_fix} valid={valid}")
    print("PASS" if maxd <= 1 and ok else "FAIL")
    return 0 if maxd <= 1 and ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
