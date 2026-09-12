#!/usr/bin/env python3
"""Trigger the board's screenshot mode and save the returned frame as a PNG.

Usage: py_efx.cmd tools/screenshot.py [COM11] [out.png]
"""
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
out = sys.argv[2] if len(sys.argv) > 2 else "screenshot.raw"
W, H = 320, 240
N = W * H * 3

s = serial.Serial(port, 115200, timeout=0.2)
s.write(b"P")
print("trigger sent, reading %d bytes..." % N)

buf = b""
t0 = time.time()
while time.time() - t0 < 40:
    d = s.read(65536)
    if not d:
        continue
    buf += d
    if b"SHOT\n" in buf:
        body = buf.split(b"SHOT\n", 1)[1]
        if len(body) >= N + len("\nENDS\n"):
            buf = body
            break
        buf = body
print("collected %d bytes in %.1fs" % (len(buf), time.time() - t0))
raw = buf[:N]
if len(raw) < N:
    raise SystemExit("short read: %d" % len(raw))
open(out, 'wb').write(raw)
s.close()
print("saved", out)
