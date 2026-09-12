#!/usr/bin/env python3
"""Wrap the pre-rendered stage map for its SPI-flash slot (0x400000).

Layout: 'QBM1' | u32 length | u32 0 | u32 0 | <argb bytes>
"""
import struct
import sys

src = sys.argv[1] if len(sys.argv) > 1 else "firmware/build/qb_map.bin"
dst = sys.argv[2] if len(sys.argv) > 2 else "firmware/build/qb_map_flash.bin"
data = open(src, "rb").read()
open(dst, "wb").write(b"QBM1" + struct.pack("<III", len(data), 0, 0) + data)
print("flash map: %s (%d bytes = 16 header + %d map)" % (dst, len(data) + 16, len(data)))
