import sys
from pathlib import Path
from jtag_reload import execute, ROOT, BUILD

pat = (ROOT/'logs/pat64k.bin').as_posix()
elf = (BUILD/'blit.elf').as_posix()
mode = sys.argv[1] if len(sys.argv) > 1 else 'range'

pat256 = (ROOT/'logs/pat256.bin').as_posix()
pat4k = (ROOT/'logs/pat4k.bin').as_posix()
tests = {
    'whole256': f'echo "R: [load_image {{{pat256}}} 0x00c00000 bin]"\necho "V: [read_memory 0x00c00000 32 4]"',
    'range256': f'echo "R: [load_image {{{pat256}}} 0x00c00000 bin 0 256]"\necho "V: [read_memory 0x00c00000 32 4]"',
    'whole4k':  f'echo "R: [load_image {{{pat4k}}} 0x00c00000 bin]"\necho "V: [read_memory 0x00c00000 32 4]"',
    'range4k':  f'echo "R: [load_image {{{pat4k}}} 0x00c00000 bin 0 4096]"\necho "V: [read_memory 0x00c00000 32 4]"',
    'range_off':f'echo "R: [load_image {{{pat4k}}} 0x00c00000 bin 1024 256]"\necho "V0: [read_memory 0x00c00000 32 2]"\necho "V1: [read_memory 0x00c00400 32 4]"',
    'whole64k': f'echo "R: [load_image {{{pat}}} 0x00c00000 bin]"\necho "V: [read_memory 0x00c00000 32 4]"',
    'elf':      f'echo "R: [load_image {{{elf}}}]"\necho "V: [read_memory 0x00800000 32 8]"',
}
cmd = 'halt\n' + tests[mode] + '\nshutdown\n'
print(execute(cmd, Path(f'logs/diag_lv_{mode}.log'), timeout=90))
