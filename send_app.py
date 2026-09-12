"""Send a DDR application image to the UART bootloader.

Protocol (all little-endian): 'APP1' | u32 length | payload | u32 byte-sum
Usage: python send_app.py [COM11] [firmware/build/app.bin]
"""
import struct
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
path = sys.argv[2] if len(sys.argv) > 2 else "firmware/build/app.bin"
data = open(path, "rb").read()

def send_chunked(s, blob, size=64, gap=0.004):
    """Write in small chunks: a large burst can stall the FT4232H channel."""
    for i in range(0, len(blob), size):
        s.write(blob[i:i + size])
        s.flush()
        time.sleep(gap)


def transfer(port, data):
    frame = (b"APP1" + struct.pack("<I", len(data)) + data +
             struct.pack("<I", sum(data) & 0xFFFFFFFF))
    # JTAG programming makes the FT4232H re-enumerate; wait for the port to
    # come back before the first attempt.
    for _ in range(40):
        try:
            serial.Serial(port, 115200).close()
            break
        except Exception:  # noqa
            time.sleep(0.5)
    for attempt in range(1, 6):
        try:
            with serial.Serial(port, 115200, timeout=0.5, write_timeout=5) as s:
                s.reset_input_buffer()
                s.reset_output_buffer()
                # If an application is already running, 'R' makes it jump back to
                # the on-chip bootloader; if the bootloader is already waiting,
                # these bytes are skipped while it hunts for the APP1 magic.
                send_chunked(s, b"R" * 64)
                time.sleep(0.2)
                s.read(4096)
                send_chunked(s, frame)
                deadline = time.time() + 20
                buf = b""
                while time.time() < deadline:
                    chunk = s.read(1024)
                    if chunk:
                        buf += chunk
                        sys.stdout.write(chunk.decode("ascii", "replace"))
                        sys.stdout.flush()
                    if b"OK len=" in buf or b"ERR" in buf:
                        break
                    time.sleep(0.05)
                if b"OK len=" in buf:
                    end = time.time() + 2.0
                    while time.time() < end:
                        chunk = s.read(1024)
                        if chunk:
                            buf += chunk
                            sys.stdout.write(chunk.decode("ascii", "replace"))
                            sys.stdout.flush()
                return buf
        except Exception as e:  # noqa
            print("\nattempt %d failed: %s; retrying" % (attempt, e))
            time.sleep(0.5)
    return b""


buf = transfer(port, data)
ok = b"OK len=" in buf
print("\nSEND %s (%d bytes)" % ("PASS" if ok else "FAIL", len(data)))
sys.exit(0 if ok else 1)
