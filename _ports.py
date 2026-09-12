"""Enumerate serial ports and read whatever the board prints on each.

Usage: py_efx.cmd _ports.py [seconds]
"""
import sys
import time

import serial
from serial.tools import list_ports

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 4.0
cands = list(list_ports.comports())
print("ports: " + ", ".join("%s(%s)" % (p.device, p.description) for p in cands))
for p in cands:
    try:
        with serial.Serial(p.device, 115200, timeout=0.2) as s:
            buf = b""
            end = time.time() + secs
            while time.time() < end:
                d = s.read(8192)
                if d:
                    buf += d
            text = buf.decode("ascii", "replace").replace("\r", "")
            print("%-8s %6d bytes" % (p.device, len(buf)))
            if buf:
                print("   >>> " + text[:600].replace("\n", " | "))
    except Exception as e:
        print("%-8s ERROR %s" % (p.device, e))
