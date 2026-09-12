"""List serial ports and read a few seconds from each (board bring-up check)."""
import sys, time
import serial
from serial.tools import list_ports
secs = float(sys.argv[1]) if len(sys.argv) > 1 else 3.0
ports = list(list_ports.comports())
print("ports:", ", ".join("%s(%s)" % (p.device, p.description[:28]) for p in ports) or "NONE")
for p in ports:
    if "USB Serial" not in (p.description or ""):
        continue
    try:
        with serial.Serial(p.device, 115200, timeout=0.2) as s:
            buf = b""
            end = time.time() + secs
            while time.time() < end:
                d = s.read(8192)
                if d:
                    buf += d
            print("%-8s %5d bytes  %s" % (p.device, len(buf), buf[:200].decode("ascii", "replace").replace("\r", "")))
    except Exception as e:
        print("%-8s ERROR %s" % (p.device, e))
