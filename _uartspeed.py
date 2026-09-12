"""Ground-truth timing: timestamp every UART line and derive the real FPS.

The on-board draw_us/present_us numbers depend on assuming the CLINT ticks at
100 MHz. This script instead uses the host clock: the board prints one line
every 120 frames, so the wall-clock spacing between lines gives the true frame
rate, and the frame= field gives a second, independent estimate.

Usage: py_efx.cmd _uartspeed.py [COM11] [seconds]
"""
import re
import sys
import time

import serial

port = sys.argv[1] if len(sys.argv) > 1 else "COM11"
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 20.0

pat = re.compile(r"vf=([0-9a-f]+)\s+frame=([0-9a-f]+)\s+st=([0-9a-f]+)\s+alive=([0-9a-f]+)\s+drawn=([0-9a-f]+)\s+"
                 r"kills=([0-9a-f]+)\s+coins=([0-9a-f]+)\s+lv=([0-9a-f]+)\s+hp=([0-9a-f]+)\s+"
                 r"w=([0-9a-f]+)\s+cmds=([0-9a-f]+)\s+draw_us=([0-9a-f]+)\s+per_cmd_us=([0-9a-f]+)")

t0 = time.time()
buf = b""
lines = []
with serial.Serial(port, 115200, timeout=0.2) as s:
    while time.time() - t0 < secs:
        d = s.read(4096)
        if not d:
            continue
        buf += d
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            text = raw.decode("ascii", "replace").replace("\r", "")
            now = time.time() - t0
            if not text:
                continue
            m = pat.search(text)
            if m:
                g = [int(x, 16) for x in m.groups()]
                vf, f, st, alive, drawn, kills, coins, lv, hp, w, cmds, du, pcu = g
                lines.append((now, vf))
                print("%7.3fs  vf=%-6d frame=%-6d st=%d alive=%-4d drawn=%-4d cmds=%-4d draw_us=%-6d per_cmd=%-5.1f"
                      % (now, vf, f, st, alive, drawn, cmds, du, pcu / 10.0))
            else:
                print("%7.3fs  | %s" % (now, text))

if len(lines) >= 2:
    (t_a, f_a), (t_b, f_b) = lines[0], lines[-1]
    dt = t_b - t_a
    df = f_b - f_a
    print("\n--- %d samples over %.2fs: %.1f frames/s (board frame counters), "
          "%.1f lines/s ---"
          % (len(lines), dt, df / dt, len(lines) / secs))
else:
    print("\n--- not enough samples ---")
