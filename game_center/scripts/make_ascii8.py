#!/usr/bin/env python3
"""Build the 8x8 ASCII atlas used by the branch shmup and ECS HUDs.

The source table is the public-domain font8x8_basic.h already kept with the
game-center scripts. Each glyph is expanded to 8x8 ARGB8888, with 0x00000000
for off pixels so main's COPY+key path skips the glyph background.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / "game_center" / "scripts" / "font8x8_basic.h"
DST = ROOT / "game_center" / "assets" / "build" / "ascii8.bin"


def main():
    text = SRC.read_text(encoding="utf-8")
    rows = {}
    for line in text.splitlines():
        if "0x" not in line or "{" not in line:
            continue
        vals = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]{1,2}", line)]
        if len(vals) == 8:
            rows[len(rows)] = vals

    out = bytearray()
    for ch in range(32, 127):
        glyph = rows.get(ch) or [0] * 8
        for y in range(8):
            bits = glyph[y]
            for x in range(8):
                on = (bits >> x) & 1
                out += b"\xff\xff\xff\xff" if on else b"\x00\x00\x00\x00"

    DST.parent.mkdir(parents=True, exist_ok=True)
    DST.write_bytes(out)
    print(f"ascii8: 95 glyphs -> {DST} ({len(out)} bytes)")


if __name__ == "__main__":
    main()
