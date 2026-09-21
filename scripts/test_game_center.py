"""Run the real game-center input and renderers on a host DMA model."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent


def main():
    with tempfile.TemporaryDirectory(prefix='gc-tests-') as directory:
        for name in ('gc_common', 'gc_shmup', 'gc_ecs', 'gc_qb'):
            binary = Path(directory) / name
            subprocess.run([
                os.environ.get('CC', 'gcc'), '-D_GNU_SOURCE', '-DKIT_HOST',
                '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-function', '-Wno-unused-variable',
                '-ffunction-sections', '-fdata-sections', '-fno-builtin', '-fno-pie', '-no-pie',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-Wl,--gc-sections,-Ttext-segment=0x10000000',
                '-I', 'firmware', '-I', 'game_center/firmware',
                '-I', 'game_center/firmware/qb', '-I', 'game_center/firmware/qb/gen',
                '-I', 'embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include',
                f'tests/test_{name}.c', '-o', str(binary)], cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=90)


if __name__ == '__main__':
    main()
