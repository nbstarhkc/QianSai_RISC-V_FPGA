"""Cold-boot check for the flashed ecs build.

JTAG-reprograms the bitstream (= a power-on load, per the README) and does NOT
spam 'R', so the on-chip loader takes its flash path after the 1.5 s window:
it copies the application from 0x380000 and the tile atlas from 0x400000 into
DDR, then jumps. The serial port is opened before programming so the loader's
own lines ("BOOT: running application from SPI flash", "stage map copied") are
captured as proof; then 'P' grabs a screenshot.
"""
import re
import subprocess
import sys
import threading
import time

import serial

PORT = "COM11"
ROOT = r"C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\riscv_hdmi"
PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
BIT = ROOT + r"\outflow\riscv_hdmi.bit"
RAW = ROOT + r"\shot_now.raw"


def run(cmd, timeout=300):
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=timeout)
    return r.stdout + r.stderr


def connect():
    for _ in range(40):
        try:
            return serial.Serial(PORT, 115200, timeout=0.1)
        except Exception:
            time.sleep(0.5)
    raise SystemExit("cannot open " + PORT)


def main():
    out = run(["cmd", "/d", "/c", PGM, "--list_usb"])
    urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", out)
    if len(urls) != 1:
        raise SystemExit("expected one FT4232H channel B")
    print("jtag url:", urls[0], flush=True)

    s = connect()                       # open FIRST: JTAG re-enumerates the FTDI
    log = []

    def jtag():
        log.append(run(["cmd", "/d", "/c", PGM, BIT, "-m", "jtag", "--url", urls[0],
                        "--board_profile", "Generic Board Profile Using FT4232H",
                        "--jtag_clock_freq", "6000000"]))

    threading.Thread(target=jtag, daemon=True).start()
    boot_txt = b""
    t0 = time.time()
    while time.time() - t0 < 100:
        try:
            d = s.read(65536)
        except Exception:               # the port disappears while JTAG runs
            try:
                s.close()
            except Exception:
                pass
            s = connect()
            continue
        if d:
            boot_txt += d
        if b"SURV vf=" in boot_txt or b"BOOT: running application" in boot_txt:
            break
    if not log or "finished with JTAG programming" not in log[0]:
        raise SystemExit("JTAG programming failed")
    print("UART during boot:\n" + boot_txt.decode("ascii", "replace").replace("\r", ""), flush=True)

    ok_flash = b"from SPI flash" in boot_txt
    ok_tiles = b"stage map copied" in boot_txt
    print("flash app boot line :", "YES" if ok_flash else "NO", flush=True)
    print("tile atlas copied   :", "YES" if ok_tiles else "NO", flush=True)

    time.sleep(6)                       # let it play a moment, then screenshot
    buf = b""
    s.write(b"P")
    t0 = time.time()
    while time.time() - t0 < 120:
        d = s.read(65536)
        if d:
            buf += d
        if b"SHOT\n" in buf and b"ENDS" in buf:
            break
    if b"SHOT\n" in buf:
        raw = buf.split(b"SHOT\n", 1)[1].split(b"ENDS", 1)[0]
        open(RAW, "wb").write(raw)
        print("shot %d bytes -> %s" % (len(raw), RAW))
    else:
        print("screenshot failed: %r" % buf[-120:])
    s.close()
    sys.exit(0 if (ok_flash and ok_tiles) else 1)


if __name__ == "__main__":
    main()
