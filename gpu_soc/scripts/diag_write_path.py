"""Compare the write_memory and load_image paths into the bad DDR tail."""
import struct
from pathlib import Path

from build_firmware import ROOT
from jtag_reload import execute

PROBE = 0x00C20000

pat_a = [0x11111111 + i for i in range(16)]
pat_b = [0x22222222 + i for i in range(16)]

payload = ROOT / 'logs/write_probe.bin'
payload.write_bytes(b''.join(struct.pack('<I', v) for v in pat_b))

def dump(tag):
    return f'echo "{tag} [read_memory 0x{PROBE:08x} 32 16]"'

script = f"""
halt
{dump('BEFORE')}
write_memory 0x{PROBE:08x} 32 {{{' '.join('0x%08x' % v for v in pat_a)}}}
{dump('AFTER_WRITE')}
load_image {{{payload.as_posix()}}} 0x{PROBE:08x} bin
{dump('AFTER_LOAD')}
load_image {{{(ROOT / 'firmware/build/reload.bin').as_posix()}}} 0xf9001000 bin
resume 0xf9001000
sleep 10
halt
{dump('AFTER_FLUSH')}
resume 0xf9001080
sleep 500
halt
{dump('AFTER_LAUNCH')}
resume
shutdown
"""

log = execute(script, Path('logs/diag_write_path.log'), timeout=120)
print(log)
print('want A:', ' '.join('%08x' % v for v in pat_a))
print('want B:', ' '.join('%08x' % v for v in pat_b))
