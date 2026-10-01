import zlib
from pathlib import Path

for p in [
    Path("game_center/assets/build/ecs_tiles.bin"),
    Path("game_center/assets/build/ecs_atlas.bin"),
    Path("game_center/assets/sh_atlas.bin"),
    Path("game_center/assets/build/ascii8.bin"),
]:
    data = p.read_bytes()
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
    blob = c.compress(data) + c.flush()
    print(p.name, len(data), len(blob))
