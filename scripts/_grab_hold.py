#!/usr/bin/env python3
"""Ask the running firmware for a safe capture hold and dump the front buffer
over JTAG at full RGB888. Port is released afterwards (any key resumes)."""
import argparse
import subprocess
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('--out', type=Path, default=ROOT / 'logs' / 'frames' / 'gc_hold.bmp')
ap.add_argument('--port', default='COM22')
ap.add_argument('--baud', type=int, default=230400)
args = ap.parse_args()

ser = serial.Serial(args.port, args.baud, timeout=0.2)
ser.read(65536)
ser.write(b'%')
buf = ''
t0 = time.time()
while time.time() - t0 < 8.0:
    d = ser.read(8192)
    if d:
        buf += d.decode('ascii', errors='replace')
        if 'GC hold' in buf:
            break
ok = 'GC hold' in buf
print('hold:', ok, '' if ok else repr(buf[-160:]))
if ok:
    subprocess.run([sys.executable, str(ROOT / 'scripts' / 'capture_frame_jtag.py'),
                    '--out', str(args.out)], check=True)
    ser.write(b' ')
    time.sleep(0.4)
ser.close()
