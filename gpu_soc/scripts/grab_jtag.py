"""纯 JTAG 验证:读信箱里的帧率 + dump 前端缓冲转 BMP(不碰串口,避免 FTDI 冲突)。

信箱(见 firmware/gcenter.c:431):M(0)=0x600dc0de 魔术, M(4)=frames,
M(8)=hw_fps, M(12)=sw_fps  → 基址 0xf9007e00。
前端缓冲地址来自视频寄存器 V(0x10) = 0xf8100110。
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

W, H = 640, 360
FB_BYTES = W * H * 4


def bmp(path, w, h, px_rgb):
    rs = (w * 3 + 3) // 4 * 4
    rows = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray()
        base = y * w
        for x in range(w):
            r, g, b = px_rgb[base + x]
            row += bytes((b, g, r))
        row += b'\x00' * (rs - len(row))
        rows += row
    out = bytearray()
    out += struct.pack('<2sIHHI', b'BM', 14 + 40 + len(rows), 0, 0, 14 + 40)
    out += struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(rows), 2835, 2835, 0, 0)
    out += rows
    Path(path).write_bytes(out)


def main():
    tag = sys.argv[1] if len(sys.argv) > 1 else 'jtag'
    log = ROOT / 'logs' / f'grabjtag_{tag}.log'
    out = ROOT / 'logs' / 'frames' / f'jtag_{tag}.bin'
    script = f'''
halt
echo "MAIL=[read_memory 0xf9007e00 32 4]"
echo "FRONT=[read_memory 0xf8100110 32 1]"
dump_image {out.as_posix()} 0x00100000 {FB_BYTES}
resume
shutdown
'''
    text = execute(script, log, timeout=600)
    mail = front = None
    for line in text.splitlines():
        if line.startswith('MAIL='):
            toks = line.split('=[', 1)[1].rstrip(']').split()
            mail = [int(t, 16) for t in toks]
        if line.startswith('FRONT='):
            front = int(line.split('=[', 1)[1].split(']')[0].split()[0], 16)
    print('mailbox magic/frames/hw_fps/sw_fps =', [hex(v) for v in (mail or [])])
    if mail and len(mail) >= 3:
        print('hw_fps =', mail[2])
    print('front buffer reg =', hex(front) if front is not None else None)
    data = out.read_bytes()
    print('dumped', len(data), 'bytes')
    px = []
    for i in range(0, FB_BYTES, 4):
        v = struct.unpack_from('<I', data, i)[0]
        px.append(((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff))
    bmp_path = ROOT / 'logs' / 'frames' / f'jtag_{tag}.bmp'
    bmp(bmp_path, W, H, px)
    print('wrote', bmp_path)


if __name__ == '__main__':
    main()
