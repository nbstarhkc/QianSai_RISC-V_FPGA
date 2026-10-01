from pathlib import Path
from jtag_reload import execute, ROOT

pat = (ROOT/'logs/pat64k.bin').as_posix()
cmd = f"""halt
load_image {{{pat}}} 0x00c00000 bin 0 65536
echo "W0: [read_memory 0x00c00000 32 4]"
echo "W1: [read_memory 0x00c00004 32 4]"
echo "WFFFC: [read_memory 0x00c0fffc 32 4]"
echo "W10000: [read_memory 0x00c10000 32 4]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_loadimg.log')))
