#!/usr/bin/env python3
"""bake_board_assets.py — 把 PC 仿真的素材烘成板端 app 能直接用的 blob + 表。

产出（firmware/assets/）：
  atlas_blob.bin / atlas_table.h     图集 cell 像素按 DDR 顺序打包（每 cell 4 字节对齐）
  barrage_blob.bin / barrage_table.h 弹幕二进制串接（每个 4 字节对齐，可原地解析）

为什么要烘：板端 640 KiB 的 app 区塞不下 575 KiB 的 atlas.bin（sheet 里大半是空隙），
但 85 个 cell 的**实际像素只有 235 KiB**；而且 d2_init 在 PC 上会把超限 cell 降采样、
再逐个 blit2_alloc 拷进 DDR —— 这些都可以在 PC 上一次算好，板端只做一次 memcpy，
顺带省掉了在板上跑浮点缩放的机会。

用法：python tools/bake_board_assets.py [--modes normal,simple,...]
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(ROOT, "firmware", "assets")

ATLAS_MAGIC = 0x32525241          # 'ARR2'
D2_MAX_CELLS = 160
# 引擎 affine 的源上限（RTL dims_aff_ok）：sw,sh<=64 且 sw*sh<=4096
AFF_MAX_W = 64
AFF_MAX_H = 64
AFF_MAX_PX = 4096


def load_atlas(path):
    d = open(path, "rb").read()
    magic, W, H, N = struct.unpack_from("<IIII", d, 0)
    if magic != ATLAS_MAGIC:
        sys.exit("bad atlas magic %08x" % magic)
    if N > D2_MAX_CELLS:
        sys.exit("too many cells")
    ent = []
    off = 16
    for _ in range(N):
        name, x, y, w, h, ax, ay, nominal = struct.unpack_from("<40siiiiiif", d, off)
        off += 68   # char[40] + 6*int32 + float
        ent.append({"name": name.split(b"\0")[0].decode("ascii", "replace"),
                    "x": x, "y": y, "w": w, "h": h, "ax": ax, "ay": ay,
                    "nominal": nominal})
    sheet = d[off:off + W * H * 4]
    if len(sheet) != W * H * 4:
        sys.exit("short sheet")
    return W, H, ent, sheet


def cell_pixels(W, H, sheet, e):
    """照 d2_init：先按行拷进连续内存（BGRA 原样），超限的做面积平均降采样。"""
    x, y, w, h = e["x"], e["y"], e["w"], e["h"]
    px = bytearray(w * h * 4)
    for row in range(h):
        s = ((y + row) * W + x) * 4
        px[row * w * 4:(row + 1) * w * 4] = sheet[s:s + w * 4]
    if w > AFF_MAX_W or h > AFF_MAX_H or w * h > AFF_MAX_PX:
        sc = 1.0
        if w > AFF_MAX_W:
            sc = AFF_MAX_W / w
        if h * sc > AFF_MAX_H:
            sc = AFF_MAX_H / h
        if w * h * sc * sc > AFF_MAX_PX:
            sc = (AFF_MAX_PX / (w * h)) ** 0.5
        nw = max(1, int(w * sc))
        nh = max(1, int(h * sc))
        out = bytearray(nw * nh * 4)
        for sy in range(nh):
            for sx in range(nw):
                x0, x1 = sx * w // nw, (sx + 1) * w // nw
                y0, y1 = sy * h // nh, (sy + 1) * h // nh
                acc = [0, 0, 0, 0]
                n = 0
                for ay in range(y0, y1):
                    for ax in range(x0, x1):
                        o = (ay * w + ax) * 4
                        acc[0] += px[o]; acc[1] += px[o + 1]
                        acc[2] += px[o + 2]; acc[3] += px[o + 3]
                        n += 1
                n = n or 1
                o = (sy * nw + sx) * 4
                out[o] = acc[0] // n; out[o + 1] = acc[1] // n
                out[o + 2] = acc[2] // n; out[o + 3] = acc[3] // n
        e["ax"] = int(e["ax"] * sc)
        e["ay"] = int(e["ay"] * sc)
        e["scaled_from"] = (w, h)
        w, h = nw, nh
    e["w"], e["h"] = w, h
    return px


def bake_atlas():
    W, H, ent, sheet = load_atlas(os.path.join(ROOT, "art2", "atlas.bin"))
    blob = bytearray()
    table = []
    for e in ent:
        px = cell_pixels(W, H, sheet, e)
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        blob += px
        table.append((e["name"], off, e["w"], e["h"], e["ax"], e["ay"], e["nominal"],
                      e.get("scaled_from")))
    with open(os.path.join(OUT, "atlas_blob.bin"), "wb") as f:
        f.write(blob)
    with open(os.path.join(OUT, "atlas_table.h"), "w", encoding="utf-8") as f:
        f.write("/* 自动生成：tools/bake_board_assets.py（改了图集就重新跑） */\n")
        f.write("#ifndef RR_ATLAS_TABLE_H\n#define RR_ATLAS_TABLE_H\n#include <stdint.h>\n\n")
        f.write("#define RR_ATLAS_BLOB_SIZE %uu\n" % len(blob))
        f.write("#define RR_ATLAS_CELLS %d\n\n" % len(table))
        f.write("typedef struct { const char* name; uint32_t off; int w, h, ax, ay; float nominal; } RrAtlasCell;\n\n")
        f.write("static const RrAtlasCell g_rr_atlas[RR_ATLAS_CELLS] = {\n")
        for n, off, w, h, ax, ay, nom, sc in table:
            cm = "  /* %dx%d -> %dx%d */" % (sc[0], sc[1], w, h) if sc else ""
            f.write('  { "%s", %uu, %d, %d, %d, %d, %.4ff },%s\n' % (n, off, w, h, ax, ay, nom, cm))
        f.write("};\n\n#endif\n")
    print("atlas: %d cells, blob %.1f KiB" % (len(table), len(blob) / 1024.0))
    return table


def bake_barrage(modes):
    root = os.path.join(ROOT, "sim", "barrage")
    mf = os.path.join(root, "manifest.txt")
    blob = bytearray()
    table = []
    for line in open(mf, encoding="utf-8"):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        p = line.split()
        if len(p) < 3:
            continue
        mode, idx, name = p[0], int(p[1]), p[2]
        if mode not in modes:
            continue
        src = os.path.join(root, mode, name.replace(".xml", ".bml"))
        if not os.path.exists(src):
            continue
        data = open(src, "rb").read()
        while len(blob) % 4:
            blob.append(0)
        off = len(blob)
        blob += data
        table.append((mode, idx, name, off, len(data)))
    with open(os.path.join(OUT, "barrage_blob.bin"), "wb") as f:
        f.write(blob)
    with open(os.path.join(OUT, "barrage_table.h"), "w", encoding="utf-8") as f:
        f.write("/* 自动生成：tools/bake_board_assets.py */\n")
        f.write("#ifndef RR_BARRAGE_TABLE_H\n#define RR_BARRAGE_TABLE_H\n#include <stdint.h>\n\n")
        f.write("#define RR_BARRAGE_BLOB_SIZE %uu\n" % len(blob))
        f.write("#define RR_BARRAGE_COUNT %d\n\n" % len(table))
        f.write("typedef struct { const char* mode; int idx; const char* name; uint32_t off; uint32_t len; } RrBarrage;\n\n")
        f.write("static const RrBarrage g_rr_barrage[RR_BARRAGE_COUNT] = {\n")
        for mode, idx, name, off, ln in table:
            f.write('  { "%s", %d, "%s", %uu, %uu },\n' % (mode, idx, name, off, ln))
        f.write("};\n\n#endif\n")
    print("barrage: %d files (%s), blob %.1f KiB"
          % (len(table), ",".join(sorted(modes)), len(blob) / 1024.0))
    return table


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--modes", default="normal",
                    help="逗号分隔的弹幕模式目录名（默认 normal；全量会让 app 超过 640 KiB 上限）")
    args = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    bake_atlas()
    bake_barrage(set(args.modes.split(",")))


if __name__ == "__main__":
    main()
