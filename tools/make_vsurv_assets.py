#!/usr/bin/env python3
"""Assets for the survivors mode, imitating Vampire Survivors.

Source art (all CC0):
  * Kenney "Topdown Shooter" - survivor + 8 distinct humanoid enemies, and the
    field ground tile (tile_01, verified uniform and seamless; the vision model
    picked it out of 55 candidates and the numeric seam check confirmed it).
  * Procedural: XP gem, coin, roast (health), chest, knife, whip slash, aura ring.
Everything is left-aligned in the atlas so a sprite is one contiguous
width x height block at the right row pitch.

Outputs: firmware/build/vs_atlas.bin, vs_bg.bin, firmware/hal/vs_sprites.h
"""
import os

import numpy as np
from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.abspath(os.path.join(ROOT, "art_src", "vs_src_art", "topdown"))
if not os.path.isdir(SRC):   # fallback: the workspace-level art copy
    SRC = os.path.abspath(os.path.join(ROOT, "..", "..", "vs_src_art", "topdown"))
if not os.path.isdir(SRC):
    SRC = os.path.join(ROOT, "art_src", "vs_src_art", "topdown")  # in-repo copy
BUILD = os.path.join(ROOT, "firmware", "build")
GEN = os.path.join(ROOT, "firmware", "hal")

# name, source file, scale. Heights stay 14-20 px: the command engine pays per
# sprite ROW (~2.6 us each), so a sprite twice as tall costs twice as much, no
# matter how narrow it is.
WANT = [
    ("player",   "survivor_stand.png", 0.46),   # 16x20
    ("zombie",   "zombie_stand.png",   0.37),   # 12x16
    ("zombie2",  "zombie_hold.png",    0.37),
    ("man",      "man_stand.png",      0.37),
    ("manbrown", "manbrown_stand.png", 0.37),
    ("manold",   "manold_stand.png",   0.37),
    ("woman",    "woman_stand.png",    0.37),   # 13x16
    ("hitman",   "hitman_stand.png",   0.37),
    ("robot",    "robot_stand.png",    0.37),
    ("soldier",  "soldier_stand.png",  0.37),
    ("big",      "soldier_stand.png",  0.62),   # 22x26 elite
]


def to_argb(im):
    """ARGB8888 with the top byte as alpha; fully transparent pixels are 0x00000000
    so the engine's colour key (key=0) skips them."""
    w, h = im.size
    px = im.load()
    out = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a < 128:
                out += b"\x00\x00\x00\x00"
            else:
                if r == 0 and g == 0 and b == 0:
                    b = 1
                out += bytes((b, g, r, 0xFF))
    return bytes(out)


def scale_to(im, scale):
    w, h = im.size
    return im.resize((max(3, int(round(w * scale))), max(3, int(round(h * scale)))), Image.LANCZOS)


# ---------------------------------------------------------------- pickups
def make_gem(size=8, color=(255, 226, 102, 255), edge=(255, 154, 46, 255)):
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    c = (size - 1) / 2.0
    for y in range(size):
        for x in range(size):
            dist = abs(x - c) + abs(y - c)
            if dist < size * 0.36:
                d.point((x, y), fill=color)
            elif dist < size * 0.44:
                d.point((x, y), fill=edge)
    return im


def make_coin(size=8):
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((0, 0, size - 1, size - 1), fill=(255, 208, 60, 255), outline=(170, 118, 20, 255))
    d.point((size // 2, size // 2), fill=(255, 246, 190, 255))
    return im


def make_roast(size=11):
    """The VS health pickup: a roast chicken."""
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((1, 3, size - 2, size - 1), fill=(214, 150, 74, 255), outline=(126, 78, 34, 255))
    d.ellipse((size // 2 - 2, 0, size // 2 + 2, 5), fill=(240, 226, 200, 255), outline=(150, 130, 110, 255))
    return im


def make_chest(w=14, h=12):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rectangle((0, 0, w - 1, h - 1), fill=(146, 96, 44, 255), outline=(74, 44, 18, 255))
    d.rectangle((0, h // 2 - 1, w - 1, h // 2 + 1), fill=(196, 152, 66, 255))
    d.rectangle((w // 2 - 2, h // 2 - 3, w // 2 + 2, h // 2 + 3), fill=(248, 214, 96, 255), outline=(120, 90, 20, 255))
    d.rectangle((0, 0, w - 1, 2), fill=(168, 116, 56, 255))
    return im


def make_knife(w=4, h=9):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rectangle((1, 0, w - 2, h - 4), fill=(226, 232, 240, 255), outline=(120, 130, 145, 255))
    d.rectangle((0, h - 3, w - 1, h - 1), fill=(120, 74, 34, 255))
    return im


def make_slash(w=46, h=20):
    """The whip arc: a crescent of pale pixels, drawn as a colour-key sprite."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(w):
        t = i / (w - 1.0)
        y = h / 2.0 - (1.0 - (2.0 * t - 1.0) ** 2) * (h / 2.0 - 2.0)
        thick = 2 if (t < 0.2 or t > 0.8) else 3
        for k in range(thick):
            yy = int(round(y)) + k
            if 0 <= yy < h:
                col = (255, 255, 236, 255) if k == 0 else (206, 214, 255, 255)
                d.point((i, yy), fill=col)
    return im


def make_ring(size=26, color=(190, 230, 140, 255)):
    """Garlic aura: a hollow ring, so the player sprite stays visible."""
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((0, 0, size - 1, size - 1), outline=color, width=2)
    d.ellipse((2, 2, size - 3, size - 3), outline=(120, 170, 90, 255))
    return im


def make_marker(size=22):
    """The player marker: a bright white/cyan ring drawn under the survivor so the
    player can instantly tell which figure is theirs (the enemy set is eight
    similar-looking humanoids)."""
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((0, 0, size - 1, size - 1), outline=(120, 255, 255, 255), width=2)
    d.ellipse((2, 2, size - 3, size - 3), outline=(255, 255, 255, 255))
    return im


def make_arrow(w=11, h=7):
    """Small white chevron drawn above the player's head."""
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(h):
        for k in range(2):
            d.point((i + k, i), fill=(255, 255, 255, 255))
            d.point((w - 1 - i - k, i), fill=(255, 255, 255, 255))
    return im


def make_zh(atlas_rows, atlas_w):
    """Chinese UI labels as 12x12 bitmaps appended to the atlas.

    Numbers and the KEY1/KEY2 hints stay in the 8x8 ASCII font: only the labels
    and messages are translated, which keeps the glyph set (and therefore both
    the atlas and the per-frame command count) small.
    """
    from PIL import ImageFont
    font_path = r"C:\Windows\Fonts\simhei.ttf"
    size = 12
    strings = [
        ("LV", "等级"), ("KILL", "击杀"), ("TIME", "时间"), ("HP", "生命"),
        ("GOLD", "金币"), ("ENEM", "敌机"), ("SPR", "精灵"),
        ("LEVELUP", "升级！"), ("CHOOSE", "选择强化"), ("DIED", "你死了"),
        ("RETRY", "按任意键重开"), ("SURVIVED", "生存成功"),
        ("TITLE", "幸存者"), ("GOAL", "存活5分钟"), ("START", "按任意键开始"),
        ("NEWW_WHIP", "新武器鞭子"), ("NEWW_WAND", "新武器魔杖"),
        ("NEWW_KNIFE", "新武器飞刀"), ("NEWW_GARLIC", "新武器大蒜"),
        ("WLV", "武器强化"), ("MAXHP", "生命上限"), ("SPEED", "移动速度"),
        ("MAGNET", "拾取范围"),
    ]
    chars = []
    for _, t in strings:
        for ch in t:
            if ch not in chars:
                chars.append(ch)
    font = ImageFont.truetype(font_path, size)
    glyphs = []
    for ch in chars:
        im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        ImageDraw.Draw(im).text((0, 0), ch, font=font, fill=(255, 255, 255, 255))
        glyphs.append(im)
    table, oy = [], atlas_rows
    for im in glyphs:
        table.append(oy)
        oy += im.size[1]
    with open(os.path.join(GEN, "vs_zh.h"), "w", encoding="utf-8") as f:
        f.write("#pragma once\n// Generated by tools/make_vsurv_assets.py - 12x12 SimHei UI glyphs\n")
        f.write("#define ZH_W %d\n" % size)
        f.write("typedef struct { const unsigned short* idx; unsigned char n; } zh_str_t;\n")
        f.write("static const unsigned short ZH_Y[%d] = {%s};\n"
                % (len(table), ",".join(str(v) for v in table)))
        for name, text in strings:
            idx = ",".join(str(chars.index(c)) for c in text)
            f.write("static const unsigned short ZH_%s_A[] = {%s};\n" % (name, idx))
            f.write("static const zh_str_t ZH_%s = {ZH_%s_A, %d};\n" % (name, name, len(text)))
    return glyphs, table, oy


def make_atlas():
    picked = []
    for name, src, scale in WANT:
        im = Image.open(os.path.join(SRC, src)).convert("RGBA")
        picked.append((name, scale_to(im, scale)))
    picked += [
        ("knife", make_knife()),
        ("gem", make_gem()),
        ("coin", make_coin()),
        ("roast", make_roast()),
        ("chest", make_chest()),
        ("slash", make_slash()),
        ("ring", make_ring()),
        ("mark", make_marker()),
        ("arrow", make_arrow()),
    ]
    maxw = max(im.size[0] for _, im in picked)
    totalh = sum(im.size[1] for _, im in picked)
    # Chinese UI glyphs live below the sprites in the same atlas, so a glyph is
    # blitted exactly like a sprite (same source stride = atlas width).
    glyphs, gz_y, atlas_h = make_zh(totalh, maxw)
    atlas = Image.new("RGBA", (maxw, atlas_h), (0, 0, 0, 0))
    table, oy = [], 0
    for name, im in picked:
        atlas.paste(im, (0, oy))
        table.append((name, oy, im.size[0], im.size[1]))
        oy += im.size[1]
    for g, gy in zip(glyphs, gz_y):
        atlas.paste(g, (0, gy))
    blob = to_argb(atlas)
    open(os.path.join(BUILD, "vs_atlas.bin"), "wb").write(blob)
    with open(os.path.join(GEN, "vs_sprites.h"), "w") as f:
        f.write("#pragma once\n")
        f.write("// Generated by tools/make_vsurv_assets.py\n")
        f.write("// CC0 art: Kenney.nl \"Topdown Shooter\" (characters, ground tile) + procedural pickups\n")
        f.write("typedef struct { const char* name; unsigned short y, w, h; } vs_sprite_t;\n")
        f.write("static const vs_sprite_t VS_SPRITES[] = {\n")
        for name, y, w, h in table:
            f.write('  {"%s", %d, %d, %d},\n' % (name, y, w, h))
        f.write("};\n")
        f.write("#define VS_ATLAS_W %d\n#define VS_ATLAS_H %d\n" % (maxw, totalh))
        for i, (name, _, _, _) in enumerate(table):
            f.write("#define VS_%s %d\n" % (name.upper(), i))
    print("atlas %dx%d -> vs_atlas.bin (%d bytes), %d sprites: %s"
          % (maxw, totalh, len(blob), len(table), [t[0] for t in table]))
    for name, _, w, h in table:
        print("   %-9s %2dx%-2d  (%d rows, ~%.0f us per blit)"
              % (name, w, h, h, h * 2.6))


def make_bg():
    """Tiled grass field with dirt patches, exactly as Vampire Survivors' ground:
    a repeating tile, slightly darkened so the sprites stay readable."""
    w, h = 640, 480
    tile = Image.open(os.path.join(SRC, "tile_01.png")).convert("RGB")
    ts = tile.size[0]
    a = np.asarray(tile).astype(np.float32)
    a *= 0.80                                   # darken so sprites pop
    tile = Image.fromarray(a.clip(0, 255).astype(np.uint8))
    rng = np.random.RandomState(7)
    img = Image.new("RGB", (w, h))
    for y in range(0, h, ts):
        for x in range(0, w, ts):
            tile = Image.fromarray(np.roll(np.roll(np.asarray(tile), rng.randint(ts), axis=0),
                                           rng.randint(ts), axis=1))
            img.paste(tile, (x, y))
    px = img.load()
    # a few dirt/scorch patches for visual variety
    for _ in range(14):
        cx, cy = rng.randint(40, w - 40), rng.randint(40, h - 40)
        r = rng.randint(24, 70)
        for y in range(max(0, cy - r), min(h, cy + r)):
            for x in range(max(0, cx - r), min(w, cx + r)):
                d = (x - cx) ** 2 + (y - cy) ** 2
                if d < r * r:
                    k = 0.86 + 0.1 * (d / float(r * r))
                    R, G, B = px[x, y]
                    px[x, y] = (int(R * k * 0.95), int(G * k * 0.92), int(B * k * 0.88))
    out = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            out += bytes((b, g, r, 0xFF))
    open(os.path.join(BUILD, "vs_bg.bin"), "wb").write(bytes(out))
    print("bg %dx%d -> vs_bg.bin (%d bytes, tiled from tile_01)" % (w, h, len(out)))


if __name__ == "__main__":
    os.makedirs(BUILD, exist_ok=True)
    make_atlas()
    make_bg()
