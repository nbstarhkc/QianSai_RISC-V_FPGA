"""Upload an asset blob to a DDR address via the bootloader's ASET frame.

Usage: python send_asset.py <addr-hex> <file> [COM11]
The asset stays in DDR across application reloads (the APP1 frame only writes
the application region), so the 2.5 MB stage map is uploaded once per power-up.
"""
import struct
import sys
import time

import serial

addr = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x00400000
path = sys.argv[2] if len(sys.argv) > 2 else "firmware/build/qb_map.bin"
port = sys.argv[3] if len(sys.argv) > 3 else "COM11"
data = open(path, "rb").read()


def send_chunked(s, blob, size=256, gap=0.002):
    for i in range(0, len(blob), size):
        s.write(blob[i:i + size])
        s.flush()
        time.sleep(gap)


frame = (b"ASET" + struct.pack("<I", addr) + struct.pack("<I", len(data)) + data +
         struct.pack("<I", sum(data) & 0xFFFFFFFF))

for attempt in range(1, 4):
    try:
        with serial.Serial(port, 115200, timeout=0.5, write_timeout=30) as s:
            s.reset_input_buffer()
            send_chunked(s, b"R" * 64)
            time.sleep(0.2)
            s.read(4096)
            print("uploading %d bytes to 0x%08X ..." % (len(data), addr), flush=True)
            t0 = time.time()
            send_chunked(s, frame)
            print("transfer done in %.1fs, waiting for reply" % (time.time() - t0), flush=True)
            buf = b""
            end = time.time() + 30
            while time.time() < end:
                d = s.read(4096)
                if d:
                    buf += d
                    sys.stdout.write(d.decode("ascii", "replace"))
                    sys.stdout.flush()
                if b"OKA " in buf or b"ERR" in buf:
                    break
            if b"OKA " in buf:
                print("ASSET PASS")
                sys.exit(0)
            print("no OKA in reply: %r" % buf[-200:])
    except Exception as e:  # noqa
        print("attempt %d failed: %s" % (attempt, e))
        time.sleep(0.5)

print("ASSET FAIL")
sys.exit(1)
