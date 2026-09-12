"""Probe candidate COM ports for board UART output.

Usage: python scan_ports.py [seconds] [port...]
"""
import sys
import time

import serial

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 1.0
ports = sys.argv[2:] or ["COM3", "COM4", "COM6", "COM7"]
for p in ports:
    try:
        with serial.Serial(p, 115200, timeout=0.15) as s:
            buf = b""
            end = time.time() + secs
            while time.time() < end:
                d = s.read(4096)
                if d:
                    buf += d
            text = buf.decode("ascii", "replace").replace("\r", "")
            hits = [k for k in ("BOOT", "APP", "GAME", "SCAN") if k in text]
            print("%-6s %5d bytes  markers=%s" % (p, len(buf), hits))
            if buf:
                print("       first: " + text[:140].replace("\n", " | "))
    except Exception as e:  # noqa
        print("%-6s ERROR %s" % (p, e))
