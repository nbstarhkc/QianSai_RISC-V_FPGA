"""Capture everything the board says across a JTAG (re)program.

The on-chip loader runs from on-chip RAM, prints its own progress over UART and
then copies the application out of SPI flash into DDR. Watching that text across
a reprogram splits "CPU never started" from "DDR traffic hangs the loader"
without needing a logic analyser.

Usage: python boot_trace.py [bitfile] [seconds] [--no-spam]

--no-spam keeps quiet during the loader's 1.5 s window, which is what a real
power-on does: the loader then takes its flash path (copy app from 0x380000 into
DDR and jump), so this mode verifies the flashed application end to end.
"""
import os
import re
import subprocess
import sys
import threading
import time

import serial

PORT = os.environ.get("RR_PORT", "COM11")
PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
HERE = os.path.dirname(os.path.abspath(__file__))
argv = [a for a in sys.argv[1:] if not a.startswith("--")]
SPAM = "--no-spam" not in sys.argv
BIT = argv[0] if argv else os.path.join(
    HERE, "..", "board", "outflow", "riscv_hdmi.bit")
SECS = float(argv[1]) if len(argv) > 1 else 25.0

lines = []
stop = threading.Event()


def stamp():
    return "%.2f" % (time.time() - t0)


def reader(port):
    buf = b""
    while not stop.is_set():
        # 端口在 JTAG 编程时会重枚举：旧线程发现句柄已关就直接退出，
        # 否则它会一直对已关闭的句柄刷 "port not open"。
        if not getattr(port, "is_open", True):
            return
        try:
            chunk = port.read(4096)
        except Exception as e:
            if not getattr(port, "is_open", True):
                return
            lines.append((stamp(), "read retry: %s" % e))
            time.sleep(0.05)
            continue
        if not chunk:
            continue
        buf += chunk
        while b"\n" in buf:
            ln, buf = buf.split(b"\n", 1)
            lines.append((stamp(), ln.decode("ascii", "replace")))
        if len(buf) > 200:
            lines.append((stamp(), buf.decode("ascii", "replace")))
            buf = b""


def connect():
    last = None
    for _ in range(60):
        try:
            return serial.Serial(PORT, 115200, timeout=0.05)
        except Exception as e:
            last = e
            time.sleep(0.25)
    print("cannot open %s: %s" % (PORT, last))
    return None


t0 = time.time()
port = connect()
if port is None:
    sys.exit(1)
print("port open", flush=True)

# Probe the *current* state before touching the FPGA: if the running design is
# alive it answers here, which also proves the harness itself is wired right.
# --no-spam skips this AND the post-program spam, so the loader keeps its flash
# path - that is what a real power-on does, and it is how the flashed
# application gets verified end to end.
if SPAM:
    port.write(b"\rR" * 40)
    port.flush()
time.sleep(1.0)
th = threading.Thread(target=reader, args=(port,), daemon=True)
th.start()

lst = subprocess.run(["cmd", "/d", "/c", PGM, "--list_usb"], capture_output=True,
                     text=True, errors="replace", timeout=120).stdout
urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", lst)
if len(urls) != 1:
    print(lst)
    sys.exit("expected exactly one FT4232H channel B url, got %r" % urls)

print("programming %s ..." % BIT, flush=True)
r = subprocess.run(["cmd", "/d", "/c", PGM, BIT, "-m", "jtag", "--url", urls[0],
                    "--board_profile", "Generic Board Profile Using FT4232H",
                    "--jtag_clock_freq", "6000000"],
                   capture_output=True, text=True, errors="replace", timeout=300)
out = r.stdout + r.stderr
print("PROGRAM %s" % ("PASS" if "finished with JTAG programming" in out else "FAIL"),
      flush=True)
if "finished with JTAG programming" not in out:
    print("\n".join(out.splitlines()[-10:]))

# Reopen: the FT4232H re-enumerates during JTAG programming.
deadline = time.time() + SECS
try:
    port.close()
except Exception:
    pass
port = None
while time.time() < deadline:
    if port is None:
        port = connect()
        if port is not None:
            print("port re-opened at %s" % stamp(), flush=True)
            stop.clear()
            th = threading.Thread(target=reader, args=(port,), daemon=True)
            th.start()
            if SPAM:
                port.write(b"R" * 64)
                port.flush()
    elif SPAM:
        try:
            port.write(b"R" * 8)
            port.flush()
        except Exception:
            port = None
    time.sleep(0.4)

stop.set()
time.sleep(0.2)
try:
    if port:
        port.close()
except Exception:
    pass

print("---- uart log (%d lines) ----" % len(lines))
for ts, ln in lines:
    print("[%s] %s" % (ts, ln))
