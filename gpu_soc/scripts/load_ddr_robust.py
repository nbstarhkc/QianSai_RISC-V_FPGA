"""Load the DDR application image with one short OpenOCD session per slice.

A single long MPSSE session stops making progress partway through this image,
leaving the tail of DDR unwritten while still reporting success. Bounding every
session to 64 KiB keeps each transfer short and lets a wedged pipe be recovered
by resetting the FT4232H and retrying just that slice.
"""
import os
import re
import subprocess
import sys
import time
from pathlib import Path

from build_firmware import ROOT, BUILD, APP_BASE
from jtag_reload import execute

IMAGE = BUILD / 'blit.bin'
CHUNK = int(os.environ.get('SOC_DDR_CHUNK', str(64 * 1024)), 0)
SLICES = ROOT / 'logs/slices'
EFINITY = Path(os.environ['EFINITY_HOME'])
RETRIES = 4

data = IMAGE.read_bytes()
SLICES.mkdir(parents=True, exist_ok=True)


def slice_for(off, blob):
    path = SLICES / ('%08x.bin' % off)
    if not path.exists() or path.read_bytes() != blob:
        path.write_bytes(blob)
    return path


def reset_usb():
    env = os.environ.copy()
    env['PYTHONHOME'] = str(EFINITY / 'python311')
    subprocess.run([str(EFINITY / 'python311/bin/python.exe'),
                    str(ROOT / 'scripts/usb_reset_ftdi.py')],
                   cwd=ROOT, env=env, capture_output=True, timeout=120)
    time.sleep(2)


def phase1_flush():
    trampoline = (BUILD / 'reload.bin').as_posix()
    script = ("""
halt
load_image {%s} 0xf9001000 bin
resume 0xf9001000
sleep 10
halt
set marker [lindex [read_memory 0xf9007e00 32 1] 0]
if {$marker != 0xcac40001} { error "cache flush trampoline did not run" }
shutdown
""" % trampoline)
    execute(script, ROOT / 'logs/ddr_phase1.log', timeout=60)


def load_slice(path, addr, expect):
    # OpenOCD renders memory as lowercase hex with a 0x prefix ("0xf8808117"),
    # so comparing the rendered text against decimal integers never matches.
    # Compare element-wise as numbers instead.
    words = ' '.join(str(int.from_bytes(expect[4 * i:4 * i + 4], 'little')) for i in range(4))
    script = ("""
halt
load_image {%s} 0x%08x bin
set v [read_memory 0x%08x 32 4]
set want {%s}
if {[llength $v] != 4} { error "slice readback short: $v" }
for {set i 0} {$i < 4} {incr i} {
    if {[expr {[lindex $v $i] != [lindex $want $i]}]} {
        error "slice readback mismatch at word $i: $v != $want"
    }
}
shutdown
""" % (path.as_posix(), addr, addr, words))
    return execute(script, ROOT / ('logs/ddr_slice_%08x.log' % addr), timeout=60)


def main():
    phase1_flush()
    total = len(range(0, len(data), CHUNK))
    done = 0
    for off in range(0, len(data), CHUNK):
        blob = data[off:off + CHUNK]
        path = slice_for(off, blob)
        addr = APP_BASE + off
        for attempt in range(1, RETRIES + 1):
            try:
                load_slice(path, addr, blob)
                break
            except Exception as exc:  # noqa: BLE001 - report and retry
                if attempt == RETRIES:
                    print('FAILED slice %08x: %s' % (off, str(exc)[-800:]))
                    return 1
                print('retry slice %08x attempt %d' % (off, attempt + 1))
                reset_usb()
        done += 1
        if done % 10 == 0 or done == total:
            print('loaded %d/%d slices (%d bytes)' % (done, total, done * CHUNK), flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
