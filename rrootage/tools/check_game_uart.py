"""Capture an already running normal game and exercise its UART controls (no programming)."""
import argparse
import os
from pathlib import Path
import time
import serial

ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--secs',type=float,default=65)
ap.add_argument('--out',required=True)
a=ap.parse_args()
events=[(1,b'q'),(10,b'd'),(11,b'd'),(12,b'd'),(14,b'a'),(15,b'a')]
with serial.Serial(os.environ.get('RR_PORT','COM11'),115200,timeout=.1) as port, \
     Path(a.out).open('wb') as log:
    start=time.monotonic()
    while time.monotonic()-start<a.secs:
        elapsed=time.monotonic()-start
        if events and elapsed>=events[0][0]:
            at,key=events.pop(0)
            port.write(key)
            log.write(('\n[host input %.1fs %r]\n' % (elapsed,key)).encode())
        data=port.read(4096)
        if data: log.write(data); log.flush()
print('Captured',a.out)
