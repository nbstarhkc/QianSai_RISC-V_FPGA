# Read-only UART capture for the element-scene RRE telemetry.
# Usage: python tmp/cap_elem.py [COM] [log] [seconds]
import sys, time
import serial

port = sys.argv[1] if len(sys.argv) > 1 else 'COM11'
log = sys.argv[2] if len(sys.argv) > 2 else 'tmp/elem_rre.log'
dur = float(sys.argv[3]) if len(sys.argv) > 3 else 300.0

s = serial.Serial(port, 230400, timeout=0.2)
out = open(log, 'w', encoding='utf-8', errors='replace')
t0 = time.time()
buf = b''
while time.time() - t0 < dur:
    buf += s.read(8192)
    if len(buf) > 65536:
        out.write(buf.decode('ascii', 'replace'))
        out.flush()
        buf = b''
out.write(buf.decode('ascii', 'replace'))
out.flush()
out.close()
print('done', log)
