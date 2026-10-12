"""map_world.png -> Flash 世界地图载荷（wm4 整图分页）。

生成 firmware/kit/world_map.bin = 32B 头 + Z_FIXED 压缩的 1024x1024 RGB565。
固件在 kit 启动时经 SPI 从 Flash 0x700000 读取、gc_inflate 解压到高位 DDR、
双线性分页合成地面。本脚本只生成载荷；写 Flash 用 stream/scripts/flash_world_map.py。

用法：python stream/scripts/build_world_map.py
"""
import struct
import zlib
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent.parent
SRC = ROOT / 'art' / 'kit' / 'ground' / 'map_world.png'
OUT = ROOT / 'firmware' / 'kit' / 'world_map.bin'
N = 1024
MAGIC = 0x574D4150  # 'WMAP'


def main():
    im = Image.open(SRC).convert('RGB')
    im = im.resize((N, N), Image.BOX)
    a = im.tobytes()  # RGB888
    out = bytearray()
    for i in range(0, len(a), 3):
        r, g, b = a[i], a[i + 1], a[i + 2]
        out += struct.pack('<H', ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9, zlib.Z_FIXED)
    z = c.compress(bytes(out)) + c.flush()
    hdr = struct.pack('<8I', MAGIC, len(z), zlib.crc32(z) & 0xffffffff, N,
                      0, 0, 0, 0)
    OUT.write_bytes(hdr + z)
    print('[world_map] %dx%d RGB565 raw=%d  Z_FIXED=%d  payload=%d -> %s' % (
        N, N, len(out), len(z), len(hdr) + len(z), OUT))


if __name__ == '__main__':
    main()
