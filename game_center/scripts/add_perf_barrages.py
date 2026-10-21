"""Append the PERF tier programs to the rRootage barrage blob.

The first 68 entries are the original rRootage programs and must keep their
offsets.  The new programs are appended under mode "perf"; that name is not in
BARRAGE_DIR_NAME, so boss_barrage_table_board() ignores them and normal stage
generation is unchanged.

Idempotent: the pristine blob is kept as barrage.base.bin and the table is
rebuilt from it on every run.  Run make_rr_assets.py afterwards to regenerate
rr_barrage_z.bin.
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
ASSETS = ROOT / 'game_center/assets/rrootage'
BLOB = ASSETS / 'barrage.bin'
BASE = ASSETS / 'barrage.base.bin'
TABLE = ROOT / 'game_center/firmware/rrootage/barrage_table.h'
PERF = [
    ('perf', 0, 't0_ring.xml', ASSETS / 'perf_bml/t0_ring.bml'),
    ('perf', 1, 't2_ring_rot.xml', ASSETS / 'perf_bml/t2_ring_rot.bml'),
    ('perf', 2, 't4_split.xml', ASSETS / 'perf_bml/t4_split.bml'),
]
ENTRY = re.compile(r'\{"([^"]*)",(\d+),"([^"]*)",(\d+)u,(\d+)u\}')


def parse_table(path):
    return [(m.group(1), int(m.group(2)), m.group(3),
             int(m.group(4)), int(m.group(5)))
            for m in ENTRY.finditer(path.read_text(encoding='utf-8'))]


def main():
    if not BASE.exists():
        BASE.write_bytes(BLOB.read_bytes())
        print(f'saved pristine blob: {BASE.name} ({BASE.stat().st_size} B)')
    base = BASE.read_bytes()
    entries = [e for e in parse_table(TABLE) if e[0] != 'perf']
    if len(entries) != 68:
        raise SystemExit(f'expected 68 base entries, found {len(entries)}')
    for _mode, _idx, _name, off, ln in entries:
        if off + ln > len(base):
            raise SystemExit(f'base entry past end: {_name} {off}+{ln}>{len(base)}')

    blob = bytearray(base)
    new = []
    for mode, idx, name, path in PERF:
        data = path.read_bytes()
        if data[:4] != b'BMLB':
            raise SystemExit(f'{path} is not BMLB')
        off = len(blob)
        blob += data
        new.append((mode, idx, name, off, len(data)))

    lines = ['#ifndef RR_BARRAGE_TABLE_H', '#define RR_BARRAGE_TABLE_H',
             '#include <stdint.h>',
             f'#define RR_BARRAGE_BLOB_SIZE {len(blob)}u',
             f'#define RR_BARRAGE_COUNT {len(entries) + len(new)}',
             'typedef struct { const char* mode; int idx; const char* name; uint32_t off,len; } RrBarrage;',
             'static const RrBarrage g_rr_barrage[RR_BARRAGE_COUNT] = {']
    for mode, idx, name, off, ln in entries + new:
        lines.append(f'  {{"{mode}",{idx},"{name}",{off}u,{ln}u}},')
    lines += ['};', '#endif', '']
    TABLE.write_text('\n'.join(lines), encoding='utf-8')
    BLOB.write_bytes(bytes(blob))
    print(f'blob: {len(base)} + {len(blob) - len(base)} = {len(blob)} B, '
          f'{len(entries) + len(new)} programs')


if __name__ == '__main__':
    main()
