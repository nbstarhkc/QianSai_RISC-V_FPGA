"""Flush the D-cache with the trampoline and hand control to the DDR image.

Does not touch Flash and does not rewrite the DDR image, so an image that is
already resident (for example loaded by the bootloader) is never damaged.
"""
from pathlib import Path

from build_firmware import ROOT
from jtag_reload import execute

trampoline = ROOT / 'firmware/build/reload.bin'

script = '''
halt
load_image {%s} 0xf9001000 bin
resume 0xf9001000
sleep 10
halt
set marker [lindex [read_memory 0xf9007e00 32 1] 0]
if {$marker != 0xcac40001} { error "Cache flush trampoline did not complete" }
resume 0xf9001080
sleep 3000
halt
echo "PC: [reg pc]"
echo "MARKER: [read_memory 0xf9007e00 32 1]"
echo "MCAUSE: [read_memory 0xf9007e04 32 1]"
echo "MEPC: [read_memory 0xf9007e08 32 1]"
echo "VID_ST: [read_memory 0xf8100104 32 1]"
echo "FRAMES1: [read_memory 0xf8100114 32 1]"
echo "UF: [read_memory 0xf8100118 32 1]"
echo "AXIERR: [read_memory 0xf810011c 32 1]"
echo "APP: [read_memory 0x00800000 32 4]"
resume
shutdown
''' % trampoline.as_posix()

print(execute(script, Path('logs/launch_app.log'), timeout=180))
