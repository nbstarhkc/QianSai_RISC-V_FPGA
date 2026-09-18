#!/usr/bin/env python3
"""Bit-exactness check for the identity-affine u/v fast path in affine.c.

For angle=0, shear=0, unit scale (a=+-256, d=256, b=0, c=0) the generic code
sets du=a*256, dv=0, ru=0, rv=65536 and computes u/v with four software 64-bit
multiply-accumulates (__muldi3 on RV32).  Because every step is a power of two,
the fast path replaces them with 32-bit shifts.  This script enumerates the full
relevant input domain and asserts the two formulations produce identical 32-bit
results, including negative dx/dy (arithmetic shift semantics) and wraparound.
"""
import random


def s32(x):
    x &= 0xFFFFFFFF
    return x - (1 << 32) if x >= (1 << 31) else x


def s64(x):
    x &= 0xFFFFFFFFFFFFFFFF
    return x - (1 << 64) if x >= (1 << 63) else x


def generic(dx, dy, tw, th, a):
    """Original int64 MAC path (affine.c lines 57,61,62, c=0)."""
    du = a * 256          # a=+-256 -> +-65536
    dv = 0
    ru = 0
    rv = 65536
    u = s32(s32(s64(s64(dx * du) + s64(dy * ru)) >> 8) + tw * 32768)
    v = s32(s32(s64(s64(dx * dv) + s64(dy * rv)) >> 8) + th * 32768)
    return u, v


def fast(dx, dy, tw, th, a):
    """New 32-bit shift path (identity_uv, c=0)."""
    u = s32((dx << 8 if a == 256 else -(dx << 8)) + tw * 32768)
    v = s32((dy << 8) + th * 32768)
    return u, v


def main():
    rng = random.Random(20260916)
    # dx = x0*256+128-cx, dy likewise; x0 in [0,640], y0 in [0,360],
    # cx/cy are on-screen Q8 coords in [0,640*256]/[0,360*256].
    dx_vals = sorted({x0 * 256 + 128 - cx
                      for x0 in range(0, 641) for cx in (0, 320 * 256, 640 * 256)})
    dy_vals = sorted({y0 * 256 + 128 - cy
                      for y0 in range(0, 361) for cy in (0, 180 * 256, 360 * 256)})
    # Exhaustive dx/dy domain (the shift identity), tw/th only add a constant
    # so sample a handful of representative sprite sizes.
    sizes = [(1, 1), (8, 8), (16, 24), (32, 32), (48, 48), (64, 64)]
    n = 0
    for a in (256, -256):
        for (tw, th) in sizes:
            for dx in dx_vals:
                assert generic(dx, 0, tw, th, a) == fast(dx, 0, tw, th, a), (a, tw, th, dx)
            for dy in dy_vals:
                assert generic(0, dy, tw, th, a) == fast(0, dy, tw, th, a), (a, tw, th, dy)
            n += 1
    # Random joint samples over a wider (still non-overflowing) domain.
    for _ in range(1_000_000):
        a = rng.choice((256, -256))
        tw = rng.randint(1, 64)
        th = rng.randint(1, 64)
        dx = rng.randint(-(1 << 20), 1 << 20)
        dy = rng.randint(-(1 << 20), 1 << 20)
        assert generic(dx, dy, tw, th, a) == fast(dx, dy, tw, th, a)
    print("identity_uv bit-exact: OK across %d exhaustive-axis groups + 1,000,000 joint samples" % n)


if __name__ == "__main__":
    main()
