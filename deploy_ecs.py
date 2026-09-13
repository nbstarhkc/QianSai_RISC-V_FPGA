"""Deploy the ecs-survivors port to the board over the UART bootloader.

Modes:
  --app-only   the tile atlas is already in DDR at 0x400000: just 'R' the
               running app back to the loader, send APP1, screenshot.
  --soft       full path without JTAG: R -> loader -> ASET tile atlas -> APP1.
  (default)    JTAG-program the FPGA first, then the --soft path; use when the
               flashed app predates the 'R' jump-back handler.

The bootloader's 1.5 s power-on window is caught by spamming 'R' (harmless
while the loader hunts for the frame magic).
"""
import re
import struct
import subprocess
import sys
import threading
import time

import serial

PORT = "COM11"
ROOT = r"C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\riscv_hdmi"
PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
BIT = ROOT + r"\outflow\riscv_hdmi.bit"
TILES = ROOT + r"\firmware\build\ecs_tiles.bin"
APP = ROOT + r"\firmware\build\ecs.bin"
SHOT = r"C:\Users\Eren_change\Desktop\some_document\code\2026qs\幸存者_原版地图.png"
RAW = ROOT + r"\shot_now.raw"
SHOT_MARK = b"SHOT\n"
END_MARK = b"ENDS"


def run_cmd(cmd, timeout=300):
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=timeout)
    return r.stdout + r.stderr


def discover_url():
    out = run_cmd(["cmd", "/d", "/c", PGM, "--list_usb"])
    urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", out)
    if len(urls) != 1:
        raise RuntimeError("expected one FT4232H channel B, got %r" % urls)
    return urls[0]


def open_port():
    for _ in range(60):
        try:
            return serial.Serial(PORT, 115200, timeout=0.05, write_timeout=10)
        except Exception:
            time.sleep(0.5)
    raise RuntimeError("cannot open " + PORT)


def jtag_program(url):
    out = run_cmd(["cmd", "/d", "/c", PGM, BIT, "-m", "jtag", "--url", url,
                   "--board_profile", "Generic Board Profile Using FT4232H",
                   "--jtag_clock_freq", "6000000"])
    print(out[-400:], flush=True)
    if "finished with JTAG programming" not in out:
        raise RuntimeError("JTAG programming did not confirm")


def send_chunks(s, blob, size=256, gap=0.002):
    for i in range(0, len(blob), size):
        s.write(blob[i:i + size])
        s.flush()
        time.sleep(gap)


def upload(s, magic, addr, blob):
    frame = magic
    if addr is not None:
        frame += struct.pack("<I", addr)
    frame += struct.pack("<I", len(blob)) + blob + struct.pack("<I", sum(blob) & 0xFFFFFFFF)
    send_chunks(s, frame)


def wait_for(s, mark, seconds):
    buf = b""
    end = time.time() + seconds
    while time.time() < end:
        d = s.read(65536)
        if d:
            buf += d
            if mark in buf:
                return buf
    return buf


def grab_screenshot(s):
    time.sleep(12)                      # banner -> title countdown -> AI plays
    s.write(b"P")
    buf = wait_for(s, END_MARK, 120)
    if SHOT_MARK not in buf:
        print("SHOT FAIL: %r" % buf[-160:], flush=True)
        return False
    raw = buf.split(SHOT_MARK, 1)[1].split(END_MARK, 1)[0]
    open(RAW, "wb").write(raw)
    print("shot %d bytes -> %s" % (len(raw), RAW), flush=True)
    try:
        from PIL import Image
        n = 320 * 240 * 3
        rgb = bytearray(n)
        rgb[0::3] = raw[2::3]
        rgb[1::3] = raw[1::3]
        rgb[2::3] = raw[0::3]
        Image.frombytes("RGB", (320, 240), bytes(rgb)).resize((640, 480), Image.NEAREST).save(SHOT)
        print("saved", SHOT, flush=True)
    except Exception as e:
        print("png conversion skipped: %s" % e, flush=True)
    return True


def send_app(s):
    app = open(APP, "rb").read()
    print("uploading app %d bytes ..." % len(app), flush=True)
    upload(s, b"APP1", None, app)
    buf = wait_for(s, b"OK len=", 180)
    if b"OK len=" not in buf:
        print("APP FAIL: %r" % buf[-160:], flush=True)
        return False
    print("app loaded (OK)", flush=True)
    return True


def send_tiles(s):
    tiles = open(TILES, "rb").read()
    print("uploading tile atlas %d bytes ..." % len(tiles), flush=True)
    upload(s, b"ASET", 0x00400000, tiles)
    buf = wait_for(s, b"OKA ", 300)
    if b"OKA " not in buf:
        print("ASSET FAIL: %r" % buf[-160:], flush=True)
        return False
    print("tile atlas uploaded (OKA)", flush=True)
    return True


def main():
    argv = set(sys.argv[1:])
    app_only = "--app-only" in argv
    soft = app_only or "--soft" in argv
    url = None if soft else discover_url()
    if url:
        print("jtag url:", url, flush=True)
    for attempt in range(1, 4):
        print("=== round %d ===" % attempt, flush=True)
        s = open_port()
        buf = b""
        thread = None
        if not soft:
            thread = threading.Thread(target=jtag_program, args=(url,), daemon=True)
            thread.start()
        t0 = time.time()
        ready = False
        while time.time() - t0 < (30 if soft else 90):
            try:
                s.write(b"R")
            except Exception:
                try:
                    s.close()
                except Exception:
                    pass
                s = open_port()
                continue
            d = s.read(4096)
            if d:
                buf += d
                if b"BOOT: waiting" in buf:
                    ready = True
                    break
            if b"SURV vf=" in buf or b"ECS SURVIVORS" in buf:
                if soft:
                    print("running app does not answer 'R'; needs JTAG round", flush=True)
                    s.close()
                    return 1
                print("old flash app booted (window missed); retrying", flush=True)
                break
        if not ready:
            s.close()
            if thread:
                thread.join(timeout=240)
            continue
        print("bootloader ready", flush=True)
        ok = True
        if not app_only:
            ok = send_tiles(s)
        if ok:
            ok = send_app(s)
        if ok:
            ok = grab_screenshot(s)
        s.close()
        if ok:
            print("DEPLOY PASS", flush=True)
            return 0
    print("DEPLOY FAIL", flush=True)
    return 1


if __name__ == "__main__":
    sys.exit(main())
