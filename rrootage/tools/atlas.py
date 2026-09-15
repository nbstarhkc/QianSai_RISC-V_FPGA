#!/usr/bin/env python3
"""atlas.py — stride-correct reader for bake_shapes2's atlas.bin.

The atlas is a rectangular sheet (default 1024 wide); a cell is a RECTANGLE in
it, so it must be sliced with the sheet's row stride, never read as a contiguous
byte range (that bug made every non-row-0 cell read as zeros).
"""
import struct
import numpy as np

ESZ = 68   # char name[40] + int x,y,w,h,ax,ay + float nominal, 4-byte aligned

def load_atlas(path):
    d = open(path, 'rb').read()
    magic, W, H, N = struct.unpack('<IIII', d[:16])
    assert magic == 0x32525241, 'bad magic %08x' % magic
    off = 16 + N*ESZ
    sheet = np.frombuffer(d, np.uint8, W*H*4, off).reshape(H, W, 4)
    cells = {}
    order = []
    for i in range(N):
        b = 16 + i*ESZ
        name = d[b:b+40].split(b'\0')[0].decode()
        x, y, w, h, ax, ay = struct.unpack('<iiiiii', d[b+40:b+64])
        nom = struct.unpack('<f', d[b+64:b+68])[0]
        rgba = sheet[y:y+h, x:x+w][:, :, [2, 1, 0, 3]].astype(np.uint8)   # BGRA -> RGBA
        cells[name] = dict(rgba=rgba, ax=ax, ay=ay, nominal=nom, x=x, y=y, w=w, h=h)
        order.append(name)
    return cells, order, W, H

ASCII = ' .:-=+*#%@'
def ascii_cell(rgba, maxcols=60):
    h, w = rgba.shape[:2]
    lum = rgba[:, :, :3].max(axis=2)
    step = max(1, w//maxcols)
    rows = []
    for r in range(0, h, step):
        line = ''
        for c in range(0, w, step):
            v = lum[r:r+step, c:c+step].max()
            line += ASCII[min(9, int(v)*10//256)]
        rows.append('|' + line + '|')
    return '\n'.join(rows)
