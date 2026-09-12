#!/usr/bin/env python3
"""Wrap the application image for the SPI-flash slot.

Layout written at 0x380000 (read by the on-chip bootloader):
    'QBAP' | u32 length | u32 0 | u32 0 | <image bytes>
"""
import struct
import sys

src = sys.argv[1] if len(sys.argv) > 1 else "firmware/build/app.bin"
dst = sys.argv[2] if len(sys.argv) > 2 else "firmware/build/qb_flash.bin"
data = open(src, "rb").read()
blob = b"QBAP" + struct.pack("<III", len(data), 0, 0) + data
open(dst, "wb").write(blob)
print("flash image: %s (%d bytes = 16 header + %d app)" % (dst, len(blob), len(data)))
