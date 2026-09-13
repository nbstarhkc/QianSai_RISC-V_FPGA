#!/usr/bin/env python3
"""Trigger the board's screenshot mode (send P after the app banner) and dump raw."""
import sys, time
import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
out = sys.argv[2] if len(sys.argv) > 2 else "screenshot.raw"
W, H, N = 320, 240, 320 * 240 * 3

s = serial.Serial(port, 115200, timeout=0.2)
t0 = time.time()
while time.time() - t0 < 10:                     # let the app boot and print its banner
    if s.read(4096):
        pass
s.write(b"P")
print("trigger sent; reading %d bytes..." % N)
buf = b""
t0 = time.time()
while time.time() - t0 < 40:
    d = s.read(65536)
    if not d:
        continue
    buf += d
    if b"SHOT\n" in buf:
        body = buf.split(b"SHOT\n", 1)[1]
        if len(body) >= N:
            print("got %d bytes in %.1fs" % (N, time.time() - t0))
            open(out, "wb").write(body[:N])
            raise SystemExit(0)
print("short read: %d" % len(buf))
raise SystemExit(1)
