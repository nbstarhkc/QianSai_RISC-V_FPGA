#!/usr/bin/env python3
"""Generate our own art for the quantum-burst port.

The repository ships placeholder images (stage-1.png is a 3-colour checkerboard,
ship/mine are near-black blobs), so this produces replacement PNGs in exactly the
same formats and sizes. Everything here is original work for this project.

  maps/stage-1.png   1664x384 16-colour scrolling space stage
  sprites/ship.png   128x80   8x5 frames of 16x16 (row 0 idle, row 1 thrust)
  sprites/mine.png   16x16    2x2 frames of 8x8 (spinning spiked mine)
  sprites/title.png  200x48   16-colour title lettering
"""
import math
import os
import random
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RES = os.path.join(ROOT, "qb", "res")

# palette: deep space blues + nebula + white
PAL = [
    (0, 0, 8), (4, 4, 24), (8, 8, 40), (12, 12, 60),
    (16, 16, 88), (24, 24, 112), (36, 36, 140), (56, 56, 168),
    (80, 80, 200), (112, 112, 224), (48, 16, 56), (80, 24, 72),
    (112, 40, 80), (160, 160, 200), (208, 208, 232), (255, 255, 255),
]


def new_image(w, h, fill=0):
    im = Image.new("P", (w, h), fill)
    flat = []
    for c in PAL:
        flat += list(c)
    im.putpalette(flat + [0] * (768 - len(flat)))
    return im


def make_stage(path):
    w, h = 1664, 384
    im = new_image(w, h, 1)
    px = im.load()
    rnd = random.Random(20260912)
    # nebula clouds
    for _ in range(7):
        cx, cy = rnd.randrange(w), rnd.randrange(h)
        r = rnd.randrange(60, 170)
        tone = rnd.choice((10, 11, 12))
        for y in range(max(0, cy - r), min(h, cy + r)):
            for x in range(max(0, cx - r), min(w, cx + r)):
                d = math.hypot(x - cx, y - cy)
                if d < r:
                    if ((x + y) & 1) == 0 and d < r * 0.75:
                        px[x, y] = tone
                    elif d < r * 0.55:
                        px[x, y] = 4
    # star field (three brightness tiers)
    for _ in range(2600):
        x, y = rnd.randrange(w), rnd.randrange(h)
        px[x, y] = rnd.choice((13, 14, 15))
    for _ in range(420):
        x, y = rnd.randrange(w), rnd.randrange(h)
        px[x, y] = 15
    # a couple of distant planets
    for (cx, cy, r, base) in ((380, 120, 46, 5), (1180, 300, 66, 4)):
        for y in range(h):
            for x in range(w):
                d = math.hypot(x - cx, y - cy)
                if d < r:
                    shade = int(3 - 3 * (x - (cx - r)) / (2 * r))
                    px[x, y] = max(2, min(9, base + shade))
                    if d > r - 2:
                        px[x, y] = 13
    # faint horizontal guide lines so scrolling is visible
    for y in range(0, h, 48):
        for x in range(w):
            if px[x, y] >= 13:
                px[x, y] = 9
    im.save(path)
    print("stage  %dx%d -> %s" % (w, h, path))


SHIP_BODY = [
    "................",
    "................",
    "................",
    ".............11.",
    "...........11111",
    ".........1111111",
    "..1....111111115",
    ".111111111111155",
    ".111111111111155",
    "..1....111111115",
    ".........1111111",
    "...........11111",
    ".............11.",
    "................",
    "................",
    "................",
]


def stamp(px, ox, oy, rows, colmap):
    for j, row in enumerate(rows):
        for i, ch in enumerate(row):
            if ch == ".":
                continue
            px[ox + i, oy + j] = colmap[ch]


def make_ship(path):
    w, h = 128, 80
    im = new_image(w, h, 0)
    px = im.load()
    body = {"1": 13, "5": 15}
    for row in range(5):
        for col in range(8):
            ox, oy = col * 16, row * 16
            if row >= 2:
                # banked variants: vertical squash/shift of the idle pose
                rows = SHIP_BODY[2 + (row - 2) * 4: 13 + (row - 2) * 4]
                if len(rows) < 11:
                    rows = SHIP_BODY[2:13]
                if col >= 4:
                    rows = rows[::-1]
                stamp(px, ox, oy + 2, rows, body)
            else:
                stamp(px, ox, oy, SHIP_BODY, body)
                if row == 1:   # thrust flame
                    for j, ln in enumerate((7, 5, 4, 2)):
                        for k in range(ln):
                            px[ox + 1 + k, oy + 8 + j - 2 + (0 if j < 2 else 0)] = 15 if j < 2 else 14
    im.save(path)
    print("ship   %dx%d -> %s" % (w, h, path))


MINE = [
    "..1..1..",
    ".111111.",
    "11111111",
    ".111111.",
    ".111111.",
    "11111111",
    ".111111.",
    "..1..1..",
]
MINE2 = [
    ".1....1.",
    "..1111..",
    ".111111.",
    "11111111",
    "11111111",
    ".111111.",
    "..1111..",
    ".1....1.",
]


def make_mine(path):
    w, h = 16, 16
    im = new_image(w, h, 0)
    px = im.load()
    cols = {"1": 12}
    stamp(px, 0, 0, MINE, cols)
    stamp(px, 8, 0, MINE2, cols)
    stamp(px, 0, 8, MINE2, cols)
    stamp(px, 8, 8, MINE, cols)
    # bright cores
    for (ox, oy) in ((0, 0), (8, 0), (0, 8), (8, 8)):
        for j in range(2, 6):
            for i in range(2, 6):
                if px[ox + i, oy + j] == 12:
                    px[ox + i, oy + j] = 13
    im.save(path)
    print("mine   %dx%d -> %s" % (w, h, path))


def make_title(path):
    # draw "QUANTUM BURST" with the bundled 8x8 font, scaled x2, two text rows
    w, h = 200, 48
    im = new_image(w, h, 0)
    px = im.load()
    font = {}
    rows = []
    fh = open(os.path.join(ROOT, "tools", "font8x8_basic.h"), encoding="utf-8").read()
    import re
    idx = 0
    for line in fh.splitlines():
        if "0x" not in line or "{" not in line:
            continue
        vals = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]{1,2}", line)]
        if len(vals) == 8:
            font[idx] = vals
            idx += 1
    line1, line2 = "QUANTUM", "BURST"
    for li, text in enumerate((line1, line2)):
        scale = 2 if li == 0 else 2
        tw = len(text) * 8 * scale
        ox = (w - tw) // 2
        oy = 8 + li * 17
        for ci, ch in enumerate(text):
            g = font.get(ord(ch)) or [0] * 8
            for y in range(8):
                for x in range(8):
                    if (g[y] >> x) & 1:
                        for dy in range(scale):
                            for dx in range(scale):
                                X, Y = ox + ci * 8 * scale + x * scale + dx, oy + y * scale + dy
                                if 0 <= X < w and 0 <= Y < h:
                                    px[X, Y] = 15 if li == 0 else 10 + (x % 3)
    im.save(path)
    print("title  %dx%d -> %s" % (w, h, path))


def main():
    # keep the originals for reference
    keep = os.path.join(ROOT, "qb", "res_placeholder")
    os.makedirs(os.path.join(keep, "maps"), exist_ok=True)
    os.makedirs(os.path.join(keep, "sprites"), exist_ok=True)
    for rel in ("maps/stage-1.png", "sprites/ship.png", "sprites/mine.png", "sprites/title.png"):
        src = os.path.join(RES, rel.replace("/", os.sep))
        dst = os.path.join(keep, rel.replace("/", os.sep))
        if os.path.exists(src) and not os.path.exists(dst):
            import shutil
            shutil.copyfile(src, dst)
    make_stage(os.path.join(RES, "maps", "stage-1.png"))
    make_ship(os.path.join(RES, "sprites", "ship.png"))
    make_mine(os.path.join(RES, "sprites", "mine.png"))
    make_title(os.path.join(RES, "sprites", "title.png"))


if __name__ == "__main__":
    main()
