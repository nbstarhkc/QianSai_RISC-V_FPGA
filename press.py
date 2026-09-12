"""Send a single byte to the board UART (e.g. 'S' to press START/A, 'R' to reload).

Usage: python press.py [byte] [COM11]
"""
import sys
import time

import serial

ch = (sys.argv[1] if len(sys.argv) > 1 else "S")[0]
port = sys.argv[2] if len(sys.argv) > 2 else "COM11"
with serial.Serial(port, 115200, timeout=0.5, write_timeout=5) as s:
    s.write(ch.encode())
    s.flush()
    time.sleep(0.05)
print("sent '%s' to %s" % (ch, port))
