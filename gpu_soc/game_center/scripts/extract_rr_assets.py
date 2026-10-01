"""Recover the exact published rRootage assets; never execute the donor image.

The branch mirrors C sources but omits its generated atlas/barrage directories.
Its checked-in deliver_bootcenter/game.bin contains both tables and both blobs.
Offsets apply ONLY to the SHA-256 below. Recovered raw assets are kept in-tree so
normal builds do not need Git, the donor branch, OpenGL, or a network connection.
"""
import hashlib
import json
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
SOURCE = '96c5f77:deliver_bootcenter/game.bin'
SHA256 = '6b351bab9e224a3c77f27aff723ff8389e28d5f6c35fb61440b73ffb7fcc13b0'


def main():
    data = subprocess.check_output(['git', 'show', SOURCE], cwd=ROOT)
    assert hashlib.sha256(data).hexdigest() == SHA256
    out = ROOT / 'game_center/assets/rrootage'
    gen = ROOT / 'game_center/firmware/rrootage'
    out.mkdir(parents=True, exist_ok=True)

    def string(addr):
        pos = addr - 0x1000
        assert 0 <= pos < len(data)
        return data[pos:data.index(0, pos)].decode('ascii')

    atlas = []
    for i in range(85):
        name, off, w, h, ax, ay, nominal = struct.unpack_from('<IIiiiif', data, 0x2d39c + i * 28)
        assert 0 < w <= 64 and 0 < h <= 64
        atlas.append((string(name), off, w, h, ax, ay, nominal))
    atlas_len = max(a[1] + a[2]*a[3]*4 for a in atlas)
    assert atlas_len == 240332
    raw = data[0x32fc4:0x32fc4 + atlas_len]
    (out / 'atlas.bin').write_bytes(raw)
    text = ['/* Exact assets from game/rrootage 96c5f77, see provenance.json. */',
            '#ifndef RR_ATLAS_TABLE_H', '#define RR_ATLAS_TABLE_H', '#include <stdint.h>',
            f'#define RR_ATLAS_BLOB_SIZE {atlas_len}u', '#define RR_ATLAS_CELLS 85',
            'typedef struct { const char* name; uint32_t off; int w,h,ax,ay; float nominal; } RrAtlasCell;',
            'static const RrAtlasCell g_rr_atlas[RR_ATLAS_CELLS] = {']
    for name, off, w, h, ax, ay, nominal in atlas:
        text.append(f'  {{"{name}",{off}u,{w},{h},{ax},{ay},{nominal:.9f}f}},')
    (gen / 'atlas_table.h').write_text('\n'.join(text + ['};', '#endif', '']), encoding='utf-8')
    barrage = []
    for i in range(68):
        mode, idx, name, off, length = struct.unpack_from('<5I', data, 0x2ce4c + i*20)
        b = data[0x6da90 + off:0x6da90 + off + length]
        header = struct.unpack_from('<11I', b)
        assert header[:2] == (0x424c4d42, 1)
        assert length == 44 + header[2]*24 + sum(header[j] for j in (3,4,5,6,10))*4 + header[7]*20
        barrage.append((string(mode), idx, string(name), off, length))
    barrage_len = max(b[3] + b[4] for b in barrage)
    assert barrage_len == 64756
    (out / 'barrage.bin').write_bytes(data[0x6da90:0x6da90 + barrage_len])
    text = ['#ifndef RR_BARRAGE_TABLE_H', '#define RR_BARRAGE_TABLE_H', '#include <stdint.h>',
            f'#define RR_BARRAGE_BLOB_SIZE {barrage_len}u', '#define RR_BARRAGE_COUNT 68',
            'typedef struct { const char* mode; int idx; const char* name; uint32_t off,len; } RrBarrage;',
            'static const RrBarrage g_rr_barrage[RR_BARRAGE_COUNT] = {']
    for mode, idx, name, off, length in barrage:
        text.append(f'  {{"{mode}",{idx},"{name}",{off}u,{length}u}},')
    (gen / 'barrage_table.h').write_text('\n'.join(text + ['};', '#endif', '']), encoding='utf-8')
    (out / 'provenance.json').write_text(json.dumps({
        'source': SOURCE, 'image_sha256': SHA256, 'atlas_cells': 85, 'barrage_files': 68,
        'assets': {name: hashlib.sha256((out/name).read_bytes()).hexdigest()
                   for name in ('atlas.bin', 'barrage.bin')}}, indent=2) + '\n')
    print('Recovered 85 atlas cells and all 68 BulletML programs from the verified branch image.')


if __name__ == '__main__':
    main()
