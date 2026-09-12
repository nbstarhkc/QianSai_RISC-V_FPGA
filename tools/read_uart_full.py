"""Read the board UART and print every complete line, untruncated.

Usage: py_efx.cmd tools/read_uart_full.py [COM11] [seconds] [grep-pattern]
"""
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 8.0
pat = sys.argv[3] if len(sys.argv) > 3 else ""

buf = b""
t0 = time.time()
with serial.Serial(port, 115200, timeout=0.2) as s:
    while time.time() - t0 < secs:
        d = s.read(8192)
        if not d:
            continue
        buf += d
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            line = raw.decode("ascii", "replace").replace("\r", "")
            if not line.strip():
                continue
            if pat and pat not in line:
                continue
            print("%6.2fs %s" % (time.time() - t0, line))
if buf.strip():
    print("%6.2fs %s" % (time.time() - t0, buf.decode("ascii", "replace").replace("\r", "")))
