#!/usr/bin/env python3
"""Build an ARGB8888 sprite atlas for the board, plus preview PNGs.

The level data indexes 32x32 sprites at tile numbers 516/532/548/564/580 (a
32x32 4bpp sprite = 16 tiles of 32 bytes). The published repository sheet only
has 148 tiles, so those indices are out of range there; its own sprites are
used in order instead. Point --sheet at a real 600-tile sheet to reproduce the
original look exactly - no C code changes needed.

Usage:
  python make_atlas.py [--sheet FILE] [--tile-base 516] [--count 5]
                       [--out firmware/build/atlas.bin] [--preview DIR]
"""
import argparse
import os
import struct
import zlib

PAL8 = [
    (0, 0, 0), (255, 255, 255), (104, 55, 43), (112, 164, 178),
    (111, 61, 134), (88, 141, 67), (53, 40, 121), (184, 199, 111),
    (111, 79, 37), (67, 57, 0), (154, 103, 89), (68, 68, 68),
    (108, 108, 108), (154, 210, 132), (108, 94, 181), (149, 149, 149)]


def quant(v):
    c = v >> 3
    return (c << 3) | (c >> 2)


def sprite_indices(sheet, tile):
    base = tile * 32
    if base + 512 > len(sheet):
        return None
    out = []
    for i in range(512):
        b = sheet[base + i]
        out.append(b & 0x0F)
        out.append(b >> 4)
    return out


def to_argb(idx):
    out = bytearray()
    for v in idx:
        if v == 0:
            out += b"\x00\x00\x00\x00"
        else:
            r, g, b = PAL8[v]
            out += bytes((quant(b), quant(g), quant(r), 0xFF))
    return bytes(out)


def hflip(argb):
    out = bytearray()
    for y in range(32):
        row = argb[y * 128:(y + 1) * 128]
        for x in range(32):
            out += row[(31 - x) * 4:(31 - x) * 4 + 4]
    return bytes(out)


def write_png(path, w, h, rgb):
    def ch(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    png = b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += ch(b"IDAT", zlib.compress(bytes(raw), 9)) + ch(b"IEND", b"")
    open(path, "wb").write(png)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sheet", default="game/assets/tigermoth.bin")
    ap.add_argument("--tile-base", type=int, default=516)
    ap.add_argument("--count", type=int, default=5)
    ap.add_argument("--out", default="firmware/build/atlas.bin")
    ap.add_argument("--preview", default="")
    a = ap.parse_args()

    sheet = open(a.sheet, "rb").read()
    tiles = len(sheet) // 32
    sprites = []
    for s in range(a.count):
        want = a.tile_base + s * 16
        # A real sheet has the sprite at `want`; otherwise fall back to the
        # repository's own sprites in order so something sensible is drawn.
        src_tile = want if want + 16 <= tiles else s * 16
        idx = sprite_indices(sheet, src_tile)
        if idx is None:
            idx = [0] * 1024
        sprites.append(to_argb(idx))
        if a.preview:
            os.makedirs(a.preview, exist_ok=True)
            rgb = bytearray()
            for v in idx:
                r, g, b = PAL8[v]
                rgb += bytes((quant(r), quant(g), quant(b)))
            k = 6
            big = bytearray()
            for y in range(32):
                row = rgb[y * 96:(y + 1) * 96]
                s2 = bytearray()
                for x in range(32):
                    s2 += row[x * 3:x * 3 + 3] * k
                big += s2 * k
            write_png(os.path.join(a.preview, "sprite_%d_tile%d.png" % (s, src_tile)),
                      32 * k, 32 * k, bytes(big))
    blob = b"".join(sprites) + b"".join(hflip(s) for s in sprites)
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    open(a.out, "wb").write(blob)
    print("sheet=%s tiles=%d; atlas=%d bytes (%d sprites + flips) -> %s"
          % (a.sheet, tiles, len(blob), a.count, a.out))


if __name__ == "__main__":
    main()
