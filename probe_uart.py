"""Identify the board UART by probing candidates with a tiny bootloader frame.

Sends 'APP1' + u32(0). The UART bootloader replies 'ERR len 0' on the right
port; a port whose writes time out is not usable. Small write first so a bad
port does not block on a large payload.

Usage: python probe_uart.py [port...]
"""
import struct
import sys
import time

import serial

ports = sys.argv[1:] or ["COM11", "COM12", "COM5"]
for p in ports:
    try:
        s = serial.Serial(p, 115200, timeout=0.5, write_timeout=2)
    except Exception as e:  # noqa
        print("%-6s open failed: %s" % (p, e))
        continue
    try:
        s.reset_input_buffer()
        s.write(b"APP1" + struct.pack("<I", 0))
        s.flush()
        time.sleep(0.3)
        reply = s.read(256)
        print("%-6s write OK, reply=%r" % (p, reply.decode("ascii", "replace")))
    except Exception as e:  # noqa
        print("%-6s write failed: %s" % (p, e))
    finally:
        s.close()
