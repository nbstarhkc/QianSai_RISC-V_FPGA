#!/usr/bin/env python3
"""Convert a raw binary to Efinity's native .hex format.

Efinity's programmer reads one byte per line as two hex digits (see
efx_pgm/export_bitstream.py, convert_hex_to_bin, which requires len(line)==3).

Usage: python bin_to_hex.py <in.bin> <out.hex>
"""
import sys

src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
with open(dst, "w", newline="\n") as f:
    for b in data:
        f.write("%02X\n" % b)
print("hex: %s (%d bytes, efx native format)" % (dst, len(data)))
