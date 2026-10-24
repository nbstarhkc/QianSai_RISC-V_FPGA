"""Capture the presented framebuffer at full RGB888 without changing firmware.

Halts/resumes the CPU briefly and reads DDR over JTAG. Run outside performance
measurements and with other board tools stopped. No synthesis or Flash write.
Unlike the small UART RGB332 preview this preserves soft alpha gradients.
"""
import argparse
import struct
import re
from pathlib import Path
from jtag_reload import execute, ROOT


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, required=True, help='output BMP path')
    args = ap.parse_args()
    output = args.out.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    raw = output.with_suffix('.bgra')
    display = (ROOT/'firmware/display.h').read_text(encoding='utf-8')
    width = int(re.search(r'#define\s+DISPLAY_W\s+(\d+)', display)[1])
    height = int(re.search(r'#define\s+DISPLAY_H\s+(\d+)', display)[1])
    # Caller must request the cooperative '%' hold before starting this tool.
    # After halting, let pending DMA and a pending present request finish.
    # Read the scanout's actual front pointer, never the CPU's working buffer.
    script = '''
set capture_status [catch {
 sleep 50
 set front [lindex [read_memory 0xf8100110 32 1] 0]
 if {$front != 0x100000 && $front != 0x200000 && $front != 0x400000} {error "Invalid front framebuffer"}
 echo "Capture front=$front"
 dump_image {%s} $front %d
} capture_error]
resume
if {$capture_status} {error $capture_error}
shutdown
''' % (raw.as_posix(),width*height*4)
    execute(script, output.with_suffix('.jtag.log'))
    pixels = raw.read_bytes()
    if len(pixels) != width * height * 4:
        raise RuntimeError('Incomplete framebuffer')
    rgb = bytearray()
    for y in range(height-1, -1, -1):
        for x in range(width):
            pos = (y * width + x) * 4
            rgb.extend(pixels[pos:pos + 3])
    header = struct.pack('<2sIHHI', b'BM', 54 + len(rgb), 0, 0, 54)
    header += struct.pack('<IiiHHIIiiII', 40, width, height, 1, 24, 0,
                          len(rgb), 2835, 2835, 0, 0)
    output.write_bytes(header + rgb)
    print('Captured full RGB888 framebuffer:', output)


if __name__ == '__main__':
    main()
