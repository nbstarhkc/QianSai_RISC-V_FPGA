#!/usr/bin/env python3
"""Assets for the ecs-survivors faithful port - everything from the game itself.

The game (apps/ecs-survivors/game_scene.h) renders:
  * the "Dungeon" layer of assets/tiled/maps/sampleMap.tmx through
    tilemap::create_tilemap_system: per cell, the tile bitmap is taken from
    assets/tiled/tilemaps/tilemap.png at the position given by
    sampleSheet.tsx (16x16, 1 px spacing, 12 columns), with tmxlite's flip
    flags applied (negative source w/h + rotation -90), and the whole layer
    is pre-rendered once at Tilemap scale 3.0 (48 px tiles). Tiles whose
    tileset entry has collide=true (ids 0-6,12,13,15,16,17,24-27) become
    static colliders - walls and the outer void block movement.
  * sprites at scale 3.0: player.png, ghost.png, dagger.png (all 16x16 -> 48 px).

This script therefore emits:
  * firmware/build/ecs_atlas.bin - the app sprite atlas: the three upstream
    textures verbatim, pre-scaled x3 exactly like the game's scale 3.0, plus
    our procedural pickups and 12 px SimHei UI glyphs.
  * firmware/build/ecs_tiles.bin - DDR tile atlas: every unique (tile, flip)
    variant the map places, sliced from the game's tileset and pre-scaled x3.
  * firmware/hal/ecs_tiles.h - atlas offsets, the per-cell variant table
    (MAP_TILES) and the solid-bitmap (MAP_SOLID) derived from the tileset's
    collide flags; the firmware pre-renders the 6144x3072 map into DDR from
    these at boot, then scrolls windows of it like the game's RenderTexture.
"""
import os
import re
import math
import xml.etree.ElementTree as ET

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
ECS_ASSETS = os.path.normpath(os.path.join(ROOT, "..", "..", "..", "tmp", "ecs", "assets"))
TILED = os.path.join(ROOT, "art_src", "ecs", "tiled")       # in-repo copy of the game's tiled assets
SRC = os.path.join(ROOT, "art_src", "ecs")
BUILD = os.path.join(ROOT, "firmware", "build")
GEN = os.path.join(ROOT, "firmware", "hal")

SCALE = 2                       # the port's on-screen scale: the game uses 3.0 in an
                                # 800x600 window; 640x480 at 3x would show only 13x10 tiles,
                                # so we render at 2x -> 32 px tiles, 20x15 tiles visible
                                # (the official view is 16.7x12.5)
TS, SPACING, COLS = 16, 1, 12   # sampleSheet.tsx
TPX = TS * SCALE                # 48 px on screen
FLIP_H, FLIP_V, FLIP_D = 0x80000000, 0x40000000, 0x20000000

WANT = [("player", "player.png"), ("ghost", "ghost.png"), ("dagger", "dagger.png")]


def to_argb(im):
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


# ---------------------------------------------------------------- pickups (ours)
def make_gem(size=8, color=(120, 180, 255, 255), edge=(70, 120, 220, 255)):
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


def make_marker(size=22):
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.ellipse((0, 0, size - 1, size - 1), outline=(120, 255, 255, 255), width=2)
    d.ellipse((2, 2, size - 3, size - 3), outline=(255, 255, 255, 255))
    return im


def make_arrow(w=11, h=7):
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for i in range(h):
        for k in range(2):
            d.point((i + k, i), fill=(255, 255, 255, 255))
            d.point((w - 1 - i - k, i), fill=(255, 255, 255, 255))
    return im


ZH_SIZE = 12
ZH_STRINGS = [
    ("LV", "等级"), ("TIME", "时间"), ("HP", "生命"),
    ("GOLD", "金币"), ("ENEM", "敌人"), ("SPR", "精灵"), ("KILL", "击杀"),
    ("LEVELUP", "升级！"), ("CHOOSE", "选择强化"), ("DIED", "你死了"),
    ("RETRY", "按KEY1重开"), ("PAUSED", "已暂停"), ("SURVIVED", "生还成功"),
    ("P1", "穿透+1"), ("P2", "多发+1"), ("P3", "弹跳+1"), ("P4", "分裂"), ("P5", "连锁"),
    ("TITLE", "幸存者"), ("GOAL", "活得越久越好"), ("START", "按KEY1开始"),
]

DAGGER_ROT_STEPS = 16          # 22.5 degrees each


def rotate_raylib(img, deg):
    """Rotate exactly the way raylib DrawTexturePro does: dest = R(deg)*(src-c)+c
    with R = [[cos,-sin],[sin,cos]], which in the y-down screen space the game
    uses reads as a CLOCKWISE rotation. Sampled nearest-neighbour (our blitter's
    rule); a padded canvas keeps the corners unclipped."""
    n = img.size[0]
    a = np.asarray(img)
    pad = n // 2
    big = np.zeros((n + 2 * pad, n + 2 * pad, 4), np.uint8)
    big[pad:pad + n, pad:pad + n] = a
    c = (n + 2 * pad) / 2.0 - 0.5
    th = math.radians(deg)
    ct, st = math.cos(th), math.sin(th)
    ys, xs = np.mgrid[0:big.shape[0], 0:big.shape[1]]
    vx, vy = xs - c, ys - c
    qx = (vx * ct + vy * st) + (n / 2.0 - 0.5)      # R(-th) * v, then source center
    qy = (-vx * st + vy * ct) + (n / 2.0 - 0.5)
    qi = np.rint(qx).astype(int)
    qj = np.rint(qy).astype(int)
    ok = (qi >= 0) & (qi < n) & (qj >= 0) & (qj < n)
    out = np.zeros_like(big)
    out[ok] = a[qj[ok], qi[ok]]
    return Image.fromarray(out[pad:pad + n, pad:pad + n])


def test_rotation(img):
    """A tip at the top must land on the right after +90 deg (clockwise, raylib
    convention) - the exact transform the game relies on to aim the dagger."""
    a = np.zeros((48, 48, 4), np.uint8)
    a[4:44, 22:26] = (0, 0, 255, 255)               # blue vertical bar
    a[4:8, 21:27] = (255, 0, 0, 255)                # red tip at the TOP
    r = np.asarray(rotate_raylib(Image.fromarray(a), 90))
    red = np.argwhere((r[:, :, 0] > 200) & (r[:, :, 1] < 80))
    blue = np.argwhere((r[:, :, 2] > 200) & (r[:, :, 0] < 80))
    assert len(red) and len(blue), "sprite vanished"
    cy, cx = red[:, 0].mean(), red[:, 1].mean()
    by, bx = blue[:, 0].mean(), blue[:, 1].mean()
    assert cx > 30 and abs(cy - 23.5) < 4, "tip should be on the RIGHT after +90: (%f,%f)" % (cx, cy)
    assert blue[:, 1].min() < 10, "tail should reach the LEFT after +90: xmin=%f" % blue[:, 1].min()
    r270 = np.asarray(rotate_raylib(Image.fromarray(a), 270))
    red2 = np.argwhere((r270[:, :, 0] > 200) & (r270[:, :, 1] < 80))
    assert red2[:, 1].mean() < 18, "tip should be on the LEFT after +270"
    r0 = np.asarray(rotate_raylib(Image.fromarray(a), 0))
    assert np.array_equal(r0, a), "0 deg must be the identity"


def make_zh(base_row):
    from PIL import ImageFont
    font = ImageFont.truetype(r"C:\Windows\Fonts\simhei.ttf", ZH_SIZE)
    chars = []
    for _, t in ZH_STRINGS:
        for ch in t:
            if ch not in chars:
                chars.append(ch)
    glyphs, table, oy = [], [], base_row   # below the sprites, never overwrite them
    for ch in chars:
        im = Image.new("RGBA", (ZH_SIZE, ZH_SIZE), (0, 0, 0, 0))
        ImageDraw.Draw(im).text((0, 0), ch, font=font, fill=(255, 255, 255, 255))
        glyphs.append(im)
        table.append(oy)
        oy += ZH_SIZE
    with open(os.path.join(GEN, "vs_zh.h"), "w", encoding="utf-8") as f:
        f.write("#pragma once\n// Generated by tools/make_ecs_assets.py - 12x12 SimHei UI glyphs\n")
        f.write("#define ZH_W %d\n" % ZH_SIZE)
        f.write("typedef struct { const unsigned short* idx; unsigned char n; } zh_str_t;\n")
        f.write("static const unsigned short ZH_Y[%d] = {%s};\n"
                % (len(table), ",".join(str(v) for v in table)))
        for name, text in ZH_STRINGS:
            idx = ",".join(str(chars.index(c)) for c in text)
            f.write("static const unsigned short ZH_%s_A[] = {%s};\n" % (name, idx))
            f.write("static const zh_str_t ZH_%s = {ZH_%s_A, %d};\n" % (name, name, len(text)))
    return glyphs, table, oy


def make_atlas():
    picked = []
    for name, fn in WANT:
        im = Image.open(os.path.join(SRC, fn)).convert("RGBA")
        assert im.size == (TS, TS), "%s is %s, expected 16x16" % (fn, im.size)
        im = im.resize((TPX, TPX), Image.NEAREST)                      # the game's scale 3.0
        if name == "dagger":
            # the game rotates the dagger sprite to the flight direction
            # (rendering::Rotation set by fire_projectile_system); the blitter has
            # no rotation, so all 16 directions are pre-baked
            test_rotation(im)
            picked += [("dagger_r%02d" % k, rotate_raylib(im, k * 360.0 / DAGGER_ROT_STEPS))
                       for k in range(DAGGER_ROT_STEPS)]
        else:
            picked.append((name, im))
    picked += [("gem", make_gem()), ("dagger_knife", make_gem(6, (226, 232, 240, 255), (120, 130, 145, 255))),
               ("coin", make_coin()), ("roast", make_roast()), ("chest", make_chest()),
               ("mark", make_marker()), ("arrow", make_arrow())]
    maxw = max(im.size[0] for _, im in picked)
    totalh = sum(im.size[1] for _, im in picked)
    glyphs, zy, atlas_h = make_zh(totalh)
    atlas = Image.new("RGBA", (maxw, atlas_h), (0, 0, 0, 0))
    table, oy = [], 0
    for name, im in picked:
        atlas.paste(im, (0, oy))
        table.append((name, oy, im.size[0], im.size[1]))
        oy += im.size[1]
    for g, gy in zip(glyphs, zy):
        atlas.paste(g, (0, gy))
    blob = to_argb(atlas)
    open(os.path.join(BUILD, "ecs_atlas.bin"), "wb").write(blob)
    with open(os.path.join(GEN, "ecs_sprites.h"), "w", encoding="utf-8") as f:
        f.write("#pragma once\n// Generated by tools/make_ecs_assets.py\n")
        f.write("// player/ghost/dagger = the upstream ecs-survivors textures verbatim (GPL-3.0)\n")
        f.write("// at the game's scale 3.0; the rest are our procedural pickups/markers\n")
        f.write("typedef struct { const char* name; unsigned short y, w, h; } ecs_sprite_t;\n")
        f.write("static const ecs_sprite_t ECS_SPRITES[] = {\n")
        for name, y, w, h in table:
            f.write('  {"%s", %d, %d, %d},\n' % (name, y, w, h))
        f.write("};\n")
        f.write("#define ECS_ATLAS_W %d\n#define ECS_ATLAS_H %d\n" % (maxw, atlas_h))
        for i, (name, _, _, _) in enumerate(table):
            f.write("#define ECS_%s %d\n" % (name.upper(), i))
            f.write("#define VS_%s %d\n" % (name.upper(), i))   # legacy alias used by the firmware
        f.write("#define ECS_DAGGER ECS_DAGGER_R00\n")
        f.write("#define ECS_DAGGER_STEPS %d\n" % DAGGER_ROT_STEPS)
    print("atlas %dx%d -> ecs_atlas.bin (%d bytes), %d sprites"
          % (maxw, atlas_h, len(blob), len(table)))


# ---------------------------------------------------------------- the game's tilemap
def apply_flip(img, flags):
    """Exact replica of create_tilemap_system.h + raylib DrawTexturePro: negative
    source width mirrors X, negative source height mirrors Y, Diagonal makes the
    height negative AND rotates -90 (counter-clockwise in raylib's y-down space,
    which absorbs the Vertical flag - verified against the raylib vertex/UV math)."""
    a = np.asarray(img)
    if flags & FLIP_D:
        a = a[::-1] if flags & FLIP_H else a[::-1, ::-1]     # S[15-c][r] / S[15-c][15-r]
        a = a.transpose(1, 0, 2)
    else:
        if flags & FLIP_H:
            a = a[:, ::-1]
        if flags & FLIP_V:
            a = a[::-1]
    return Image.fromarray(a)


def tile_image(sheet, tid):
    # the map's tileset reference has firstgid=1: layer gid g is sheet-local
    # column/row (g-1), NOT g - verified by template-matching the real game's
    # own screenshot against both mappings
    local = tid - 1
    px = (local % COLS) * (TS + SPACING)
    py = (local // COLS) * (TS + SPACING)
    return sheet.crop((px, py, px + TS, py + TS))


def read_map():
    """(width, height, gids, solid_gid_set) straight from the game's own files.
    sampleSheet.tsx <tile id=N> are sheet-LOCAL ids, so the collide set maps to
    layer gids N+1 (firstgid=1)."""
    tsx = open(os.path.join(TILED, "sampleSheet.tsx")).read()
    solid = set()
    for m in re.finditer(r'<tile id="(\d+)">(.*?)</tile>', tsx, re.S):
        tid, body = int(m.group(1)), m.group(2)
        if re.search(r'name="collide" type="bool" value="true"', body):
            solid.add(tid + 1)
    root = ET.parse(os.path.join(TILED, "sampleMap.tmx")).getroot()
    for layer in root.iter("layer"):
        if layer.get("name") == "Dungeon":
            w, h = int(layer.get("width")), int(layer.get("height"))
            gids = [int(v) for v in layer.find("data").text.split(",")]
            return w, h, gids, solid
    raise RuntimeError("Dungeon layer not found")


def make_tiles():
    mw, mh, gids, solid = read_map()
    sheet = Image.open(os.path.join(TILED, "tilemap.png")).convert("RGBA")
    variants = sorted({(g & 0x1FFFFFFF, g & 0xE0000000) for g in gids if g})
    vid = {key: i + 1 for i, key in enumerate(variants)}   # 0 = empty (void fill)

    cols = 16
    rows = (len(variants) + cols - 1) // cols
    atlas = Image.new("RGBA", (cols * TPX, rows * TPX), (0, 0, 0, 0))
    for i, (tid, flags) in enumerate(variants):
        t = apply_flip(tile_image(sheet, tid), flags).resize((TPX, TPX), Image.NEAREST)
        atlas.paste(t, ((i % cols) * TPX, (i // cols) * TPX))
    blob = to_argb(atlas)
    open(os.path.join(BUILD, "ecs_tiles.bin"), "wb").write(blob)

    map_tiles = [vid[(g & 0x1FFFFFFF, g & 0xE0000000)] if g else 0 for g in gids]
    solid_bits = bytearray((mw * mh + 7) // 8)
    for i, g in enumerate(gids):
        if (g & 0x1FFFFFFF) in solid:
            solid_bits[i >> 3] |= 1 << (i & 7)

    void_px = tile_image(sheet, 1).convert("RGB").getpixel((0, 0))   # flat void tile
    void_variant = vid.get((1, 0), 0)

    with open(os.path.join(GEN, "ecs_tiles.h"), "w") as f:
        f.write("#pragma once\n// Generated by tools/make_ecs_assets.py from the game's sampleMap.tmx\n")
        f.write("// + sampleSheet.tsx. MAP_TILES[i] = tile-atlas variant index+1 at cell i\n")
        f.write("// (0 = void, pre-filled with tile 1's colour), MAP_SOLID = the tileset's\n")
        f.write("// collide flags, the same set create_tilemap_system turns into colliders.\n")
        f.write("#define MAP_W %d\n#define MAP_H %d\n" % (mw, mh))
        f.write("#define TILE_PX %d\n" % TPX)
        f.write("#define TILE_ATLAS_COLS %d\n#define TILE_ATLAS_ROWS %d\n" % (cols, rows))
        f.write("#define TILE_ATLAS_ADDR 0x00400000u\n")
        f.write("#define MAP_N %d\n" % len(variants))
        f.write("#define MAP_VOID_VARIANT %d\n" % void_variant)
        f.write("#define MAP_VOID_BGRA 0x%02X%02X%02X%02Xu\n"
                % (void_px[2], void_px[1], void_px[0], 0xFF))
        f.write("static const unsigned short MAP_TILES[%d] = {%s};\n"
                % (len(map_tiles), ",".join(str(v) for v in map_tiles)))
        f.write("static const unsigned char MAP_SOLID[%d] = {%s};\n"
                % (len(solid_bits), ",".join(str(b) for b in solid_bits)))
    img = atlas.convert("RGB")
    img.save(os.path.join(BUILD, "ecs_tiles_preview.png"))
    print("tiles: %d variants, atlas %dx%d -> ecs_tiles.bin (%d bytes); solid ids %s"
          % (len(variants), atlas.size[0], atlas.size[1], len(blob), sorted(solid)))
    print("map %dx%d cells, %d placed tiles" % (mw, mh, sum(1 for v in map_tiles if v)))


if __name__ == "__main__":
    os.makedirs(BUILD, exist_ok=True)
    make_atlas()
    make_tiles()
