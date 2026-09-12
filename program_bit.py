"""JTAG-program the bitstream without holding the serial port open.

run_on_board.py keeps the COM port open across programming; the FT4232H
re-enumerates during JTAG programming, which invalidates that handle. This
script only programs, then the caller waits for the port and sends the app.

Usage: python program_bit.py [outflow/riscv_hdmi.bit]
"""
import re
import subprocess
import sys

import os

root = os.path.dirname(os.path.abspath(__file__))
bit = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "outflow", "riscv_hdmi.bit")
pgm = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=120)
    return r.stdout + r.stderr


lst = run(["cmd", "/d", "/c", pgm, "--list_usb"])
urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", lst)
if len(urls) != 1:
    print(lst)
    raise SystemExit("expected exactly one FT4232H channel B url, got %r" % urls)

out = run(["cmd", "/d", "/c", pgm, bit, "-m", "jtag", "--url", urls[0],
           "--board_profile", "Generic Board Profile Using FT4232H",
           "--jtag_clock_freq", "6000000"])
tail = [l for l in out.splitlines() if l.strip()][-6:]
print("\n".join(tail))
ok = "finished with JTAG programming" in out
print("PROGRAM %s  (%s)" % ("PASS" if ok else "FAIL", bit))
sys.exit(0 if ok else 1)
