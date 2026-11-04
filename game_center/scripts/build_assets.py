"""Rebuild missing or stale game-center assets before compiling firmware."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
GC = ROOT / 'game_center'


def generate(script, inputs, outputs):
    script = GC / 'scripts' / script
    sources = [script, *inputs]
    newest = max(path.stat().st_mtime_ns for path in sources)
    if any(not path.exists() or path.stat().st_mtime_ns < newest for path in outputs):
        subprocess.run([sys.executable, str(script)], cwd=ROOT, check=True)
    for path in outputs:
        if not path.is_file() or not path.stat().st_size:
            raise RuntimeError(f'Asset generator did not produce {path}')


def main():
    art = GC / 'assets/art_src'
    raw = GC / 'assets/build'
    gen = GC / 'firmware'
    raw.mkdir(parents=True, exist_ok=True)
    generate('make_previews.py', [GC / f'assets/previews/{n}.bmp' for n in ('kit','shmup','qb','ecs','rrootage')],
             [ROOT / 'firmware/locale/gc_previews.c',ROOT / 'firmware/locale/gc_previews.h'])
    generate('make_rr_assets.py', [GC / f'assets/rrootage/{n}.bin' for n in ('atlas', 'barrage')],
             [raw / f'rr_{n}_z.bin' for n in ('atlas', 'barrage')])
    generate('make_shmup_assets.py',
             [art / 'qb_src_art/sheet2x.png', art / 'qb_src_art/sheet2x.xml'],
             [GC / 'assets/sh_atlas.bin', gen / 'sh_sprites.h'])
    generate('make_ecs_assets.py', [p for p in (art / 'ecs').rglob('*') if p.is_file()],
             [raw / 'ecs_atlas.bin', raw / 'ecs_tiles.bin', gen / 'ecs_sprites.h',
              gen / 'ecs_tiles.h', gen / 'vs_zh.h'])
    font = GC / 'scripts/font8x8_basic.h'
    generate('make_ascii8.py', [font], [raw / 'ascii8.bin'])
    generate('make_compressed_assets.py',
             [GC / 'assets/sh_atlas.bin', raw / 'ecs_atlas.bin', raw / 'ecs_tiles.bin', raw / 'ascii8.bin'],
             [raw / ('gc_' + name + '_z.bin') for name in ('sh_atlas', 'ecs_atlas', 'ecs_tiles', 'ascii8')]
             + [gen / 'gc_assets.h'])
    generate('qb_assets.py', [p for p in (art / 'qb_res').rglob('*.png')] + [font],
             [ROOT / 'firmware/build' / ('qb_' + name + '.bin')
              for name in ('ship_z', 'mine_z', 'title_z', 'font_z', 'stage_z', 'stage_pal')]
             + [gen / 'qb/gen/qb_sprites.h', gen / 'qb/gen/maps.h'])


if __name__ == '__main__':
    main()
