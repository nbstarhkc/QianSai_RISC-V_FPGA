"""Read the board UART for a few seconds and print it.

Usage: python read_uart.py [COM11] [seconds]
"""
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 6.0

with serial.Serial(port, 115200, timeout=0.2) as s:
    deadline = time.time() + secs
    buf = b""
    while time.time() < deadline:
        chunk = s.read(2048)
        if chunk:
            buf += chunk
            sys.stdout.write(chunk.decode("ascii", "replace"))
            sys.stdout.flush()
print("\n--- captured %d bytes ---" % len(buf))
