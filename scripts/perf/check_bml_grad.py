"""Host A/B: board 128-bit BML gradient vs the PC __int128 reference.

Both implement:
  g = (dy << 64) / dx            (signed, trunc toward zero)
  v = (g * (x-firstX) + 2^63) >> 64   (arithmetic shift)
  value = firstY + v
The board path stores g as {uint64 lo; int64 hi} two's complement; this script
models exactly that, including the carry chain, and compares with Python ints.
"""
import random


def pc_grad(dy, dx):
    n = dy << 64
    return abs(n) // abs(dx) * (1 if (n >= 0) == (dx >= 0) else -1)


def pc_get(g, x0, y0, x):
    p = g * (x - x0)
    p += 1 << 63
    v = p >> 64
    return y0 + v


def board_grad(dy, dx):
    neg = (dy < 0) != (dx < 0)
    uy = -dy if dy < 0 else dy
    udx = -dx if dx < 0 else dx
    q = (uy << 64) // udx
    if neg:
        lo = (~q + 1) & ((1 << 64) - 1)
        hi = ((~((q >> 64) & ((1 << 64) - 1)) & ((1 << 64) - 1)) + (1 if lo == 0 else 0)) & ((1 << 64) - 1)
        s = (hi << 64) | lo
        if s >= (1 << 127):
            s -= 1 << 128
    else:
        s = q
    return s


def board_get(g, x0, y0, x):
    neg = (g < 0) != (x - x0 < 0)
    mag = -g if g < 0 else g
    p = mag * abs(x - x0)
    if neg:
        p = -p
    p += 1 << 63
    v = p >> 64          # Python >> on negative floors, same as C arithmetic shift
    return y0 + v


def main():
    rng = random.Random(20261022)
    bad = 0
    n = 500_000
    for _ in range(n):
        firstX = rng.randint(-512, 512)
        lastX = rng.randint(-512, 512)
        if lastX == firstX:
            lastX += 1
        firstY = rng.randint(-(1 << 47), 1 << 47)
        lastY = rng.randint(-(1 << 47), 1 << 47)
        x = rng.randint(min(firstX, lastX), max(firstX, lastX))
        dx = lastX - firstX
        dy = lastY - firstY
        gp = pc_grad(dy, dx)
        gb = board_grad(dy, dx)
        if gp != gb:
            bad += 1
            if bad <= 5:
                print("GRAD", dy, dx, gp, gb)
            continue
        vp = pc_get(gp, firstX, firstY, x)
        vb = board_get(gb, firstX, firstY, x)
        if vp != vb:
            bad += 1
            if bad <= 5:
                print("GET", firstX, lastX, firstY, lastY, x, vp, vb)
    print(f"samples={n} bad={bad}")
    print("PASS" if bad == 0 else "FAIL")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
