#!/usr/bin/env python3
"""Convert quantum-burst's own PNG resources (MIT, (c) Devon Powell) to what
the board needs.

The game sources are the branch's originals; only the art transport changes,
because main's DMA window is 0x00100000..0x00800000 while the branch's own RTL
had a 16 MiB aperture.

  sprites (ship 128x80, mine 16x16, title 200x48)
      -> ARGB8888 sheets + per-frame vertically flipped copies, zlib Z_FIXED raw
         deflate, embedded in the image with objcopy and expanded into the DMA
         window at start (the sheets are mostly transparent, so 185 KiB of ARGB
         costs ~2.7 KiB in the image and the 5 MiB DDR image stays in budget)
  stage  1664x384
      -> 8-bit *column-major* index plane, zlib Z_FIXED raw deflate, plus a
         256-entry ARGB palette. 2.5 MiB of ARGB does not fit in the window
         next to three framebuffers, so the launcher expands the indices into
         CPU-only DDR and paints the visible 320x224 window out of a 576-column
         ring kept in the third framebuffer.
  font   8x8 (public-domain font8x8 by Daniel Hepper) for VDP_drawText

Generated headers land in game_center/firmware/qb/gen next to the sources.
"""
import os
import re
import sys
import zlib

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))          # game_center
REPO = os.path.dirname(ROOT)                                                # repo root
ART = os.path.join(ROOT, "assets", "art_src", "qb_res")
BUILD = os.path.join(REPO, "firmware", "build")
GEN = os.path.join(ROOT, "firmware", "qb", "gen")


def load_indexed(path):
    im = Image.open(path)
    assert im.mode == "P", (path, im.mode)
    pal = im.getpalette()
    idx = im.tobytes()
    return im.width, im.height, idx, pal


def to_argb(w, h, idx, pal, transparent_index0):
    out = bytearray()
    for v in idx:
        if transparent_index0 and v == 0:
            out += b"\x00\x00\x00\x00"
        else:
            r, g, b = pal[v * 3], pal[v * 3 + 1], pal[v * 3 + 2]
            out += bytes((b, g, r, 0xFF))
    return bytes(out)


def to_palette_argb(pal):
    """256 ARGB words, same byte order as to_argb()."""
    out = bytearray()
    for i in range(256):
        r, g, b = pal[i * 3], pal[i * 3 + 1], pal[i * 3 + 2]
        out += bytes((b, g, r, 0xFF))
    return bytes(out)


def flip_frames_v(argb, w, h, frame_w, frame_h, cols, rows):
    """Copy with every frame flipped vertically, same grid layout."""
    bpp = 4
    out = bytearray(len(argb))
    for a in range(rows):
        for f in range(cols):
            for y in range(frame_h):
                src_y = a * frame_h + y
                dst_y = a * frame_h + (frame_h - 1 - y)
                s = ((src_y * w) + f * frame_w) * bpp
                d = ((dst_y * w) + f * frame_w) * bpp
                out[d:d + frame_w * bpp] = argb[s:s + frame_w * bpp]
    return bytes(out)


def deflate_fixed(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
    return c.compress(data) + c.flush()


def main():
    os.makedirs(BUILD, exist_ok=True)
    os.makedirs(GEN, exist_ok=True)

    # ---- sprites (animation sheets) ----
    sprites = {}
    for name, cols, rows in (("ship", 8, 5), ("mine", 2, 2)):
        w, h, idx, pal = load_indexed(os.path.join(ART, "sprites", "%s.png" % name))
        argb = to_argb(w, h, idx, pal, True)
        flip = flip_frames_v(argb, w, h, w // cols, h // rows, cols, rows)
        raw = argb + flip
        open(os.path.join(BUILD, "qb_%s_z.bin" % name), "wb").write(deflate_fixed(raw))
        sprites[name] = dict(w=w // cols, h=h // rows, cols=cols, rows=rows,
                             off=len(argb), bytes=len(raw), z=len(deflate_fixed(raw)))
        print("%-5s %dx%d frames %dx%d %dx%d -> qb_%s_z.bin (%d bytes ARGB -> %d)"
              % (name, w, h, w // cols, h // rows, cols, rows, name,
                 len(raw), sprites[name]["z"]))

    # ---- title: ONE 200x48 sprite (the menu centres it by w and flies it in) ----
    tw, th, tidx, tpal = load_indexed(os.path.join(ART, "sprites", "title.png"))
    title_argb = to_argb(tw, th, tidx, tpal, True)
    title_raw = title_argb + title_argb
    open(os.path.join(BUILD, "qb_title_z.bin"), "wb").write(deflate_fixed(title_raw))
    print("title %dx%d -> qb_title_z.bin (%d bytes ARGB -> %d)"
          % (tw, th, len(title_raw), len(deflate_fixed(title_raw))))

    # ---- stage: column-major indices + palette ----
    mw, mh, midx, mpal = load_indexed(os.path.join(ART, "maps", "stage-1.png"))
    columns = bytearray()
    for x in range(mw):
        columns += midx[x::mw]
    packed = bytes(columns)
    stage_z = deflate_fixed(packed)
    open(os.path.join(BUILD, "qb_stage_z.bin"), "wb").write(stage_z)
    open(os.path.join(BUILD, "qb_stage_pal.bin"), "wb").write(to_palette_argb(mpal))
    print("stage %dx%d -> qb_stage_z.bin (%d bytes, Z_FIXED of %d column-major indices)"
          % (mw, mh, len(stage_z), len(packed)))

    # ---- 8x8 font for VDP_drawText ----
    font_h = open(os.path.join(ROOT, "scripts", "font8x8_basic.h"), encoding="utf-8").read()
    rows = {}
    for line in font_h.splitlines():
        if "0x" not in line or "{" not in line:
            continue
        vals = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]{1,2}", line)]
        if len(vals) == 8:
            rows[len(rows)] = vals
    font = bytearray()
    for ch in range(32, 127):
        glyph = rows.get(ch) or rows.get(ch - 32) or [0] * 8
        for y in range(8):
            bits = glyph[y]
            for x in range(8):
                on = (bits >> x) & 1
                font += b"\xff\xff\xff\xff" if on else b"\x00\x00\x00\x00"
    open(os.path.join(BUILD, "qb_font_z.bin"), "wb").write(deflate_fixed(bytes(font)))
    print("font: 95 glyphs (ASCII 32..126) -> qb_font_z.bin (%d bytes ARGB -> %d)"
          % (len(font), len(deflate_fixed(bytes(font)))))

    # ---- generated headers ----
    d, r = sprites["ship"], sprites["mine"]
    with open(os.path.join(GEN, "qb_sprites.h"), "w") as f:
        f.write("""#pragma once
// Generated by game_center/scripts/qb_assets.py - do not edit.
// The atlases are copied into the engine's DMA window by qb_hal.c at start, so
// the sprite definitions point straight at the window copies (qb_mem.h).
#include <genesis.h>
#include "qb_mem.h"

extern const unsigned char _binary_qb_ship_z_bin_start[];
extern const unsigned char _binary_qb_mine_z_bin_start[];
extern const unsigned char _binary_qb_title_z_bin_start[];
extern const unsigned char _binary_qb_font_z_bin_start[];

/* Uncompressed sizes, i.e. what gc_inflate() must produce into the window. */
#define QB_SHIP_ARGB_BYTES  %d
#define QB_MINE_ARGB_BYTES  %d
#define QB_TITLE_ARGB_BYTES %d
#define QB_FONT_ARGB_BYTES  %d

static const u16 qb_pal_null_data[16] = {0};
static const Palette qb_pal_null = { qb_pal_null_data };
static const Palette k_primarySpritePalette = { qb_pal_null_data };
static const Palette k_stage1Palette = { qb_pal_null_data };

static const SpriteDefinition k_shipSprite = {
  (const u32 *)(uintptr_t)QB_ATLAS_SHIP,
  (const u32 *)(uintptr_t)(QB_ATLAS_SHIP + %d),
  %d, %d, %d, %d, %d, %d, &qb_pal_null };

static const SpriteDefinition k_mineSprite = {
  (const u32 *)(uintptr_t)QB_ATLAS_MINE,
  (const u32 *)(uintptr_t)(QB_ATLAS_MINE + %d),
  %d, %d, %d, %d, %d, %d, &qb_pal_null };

// The menu centres the title by w and flies it in, so it is one 200x48 frame.
static const SpriteDefinition k_titleSprite = {
  (const u32 *)(uintptr_t)QB_ATLAS_TITLE,
  (const u32 *)(uintptr_t)(QB_ATLAS_TITLE + %d),
  %d, %d, %d, %d, 1, 1, &qb_pal_null };

#define QB_FONT_ATLAS ((const u32 *)(uintptr_t)QB_FONT_ADDR)
#define QB_FONT_FIRST 32
""" % (d["bytes"], r["bytes"], len(title_raw), len(font),
       d["off"], d["w"], d["h"], d["w"], d["h"], d["cols"], d["rows"],
       r["off"], r["w"], r["h"], r["w"], r["h"], r["cols"], r["rows"],
       len(title_argb), tw, th, tw, th))
    # The branch's game sources say #include "sprites.h"; firmware/sprites.h is
    # a different (Kit) header, so the quantum-burst build puts this directory
    # first in the include path and this shim keeps the original include name.
    with open(os.path.join(GEN, "sprites.h"), "w") as f:
        f.write('#pragma once\n#include "qb_sprites.h"\n')
    with open(os.path.join(GEN, "maps.h"), "w") as f:
        f.write("""#pragma once
// Generated by game_center/scripts/qb_assets.py - do not edit.
#include <genesis.h>

// SGDK's MapDefinition carries the map size; stage.c computes pixels as w*128.
typedef struct { u16 w, h; } MapDefinition;
static const MapDefinition k_stage1Map = { %d, %d };
""" % (mw // 128, mh // 128))

    # Blob sizes are checked against qb_mem.h's window layout.
    assert sprites["ship"]["bytes"] <= 0x004F5000 - 0x004E1000, "ship atlas overflow"
    assert len(title_argb) * 2 <= 0x001F3C00 - 0x001E1000, "title atlas overflow"
    assert sprites["mine"]["bytes"] <= 0x001F4400 - 0x001F3C00, "mine atlas overflow"
    assert len(font) <= 0x00200000 - 0x001F4400, "font overflow"
    assert len(packed) <= 1664 * 384, "stage index plane too large"
    print("wrote qb/gen/qb_sprites.h, qb/gen/sprites.h and qb/gen/maps.h")


if __name__ == "__main__":
    sys.exit(main())
