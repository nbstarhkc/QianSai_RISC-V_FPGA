"""deploy_app.py — (re)program the bitstream over JTAG and send an application.

This is the whole board loop in one command:
  1. JTAG-program board/outflow/riscv_hdmi.bit (a power-on-equivalent reset),
  2. spam 'R' so the on-chip loader keeps its UART path instead of flash-booting,
  3. wait for the loader's "waiting" line,
  4. send the application as an 'APP1' frame (bootloader protocol, see
     board/firmware/boot.c) and keep listening.

Usage: python deploy_app.py [app.bin] [--bit BIT] [--secs N] [--no-program]
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import threading
import time

import serial

PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
PORT = os.environ.get("RR_PORT", "COM11")
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def jtag_program(bit):
    lst = subprocess.run(["cmd", "/d", "/c", PGM, "--list_usb"], capture_output=True,
                         text=True, errors="replace", timeout=120).stdout
    urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", lst)
    if len(urls) != 1:
        print(lst)
        raise SystemExit("expected exactly one FT4232H channel B url, got %r" % urls)
    r = subprocess.run(["cmd", "/d", "/c", PGM, bit, "-m", "jtag", "--url", urls[0],
                        "--board_profile", "Generic Board Profile Using FT4232H",
                        "--jtag_clock_freq", "6000000"],
                       capture_output=True, text=True, errors="replace", timeout=300)
    out = r.stdout + r.stderr
    ok = "finished with JTAG programming" in out
    print("program %s: %s" % (bit, "PASS" if ok else "FAIL"))
    if not ok:
        print("\n".join(out.splitlines()[-10:]))
    return ok


def connect(log):
    for _ in range(80):
        try:
            return serial.Serial(PORT, 115200, timeout=0.05)
        except Exception:
            time.sleep(0.25)
    raise SystemExit("cannot open " + PORT)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin", nargs="?", default=os.path.join(ROOT, "firmware", "build", "smoke.bin"))
    ap.add_argument("--bit", default=os.path.join(ROOT, "board", "outflow", "riscv_hdmi.bit"))
    ap.add_argument("--secs", type=float, default=8.0, help="listen after the app is sent")
    ap.add_argument("--no-program", action="store_true")
    ap.add_argument("--bg-audit", help="run background audit: features,burst,moving")
    ap.add_argument("--perf-config", help="fixed replay configuration: extension_mask,dense_only")
    ap.add_argument("--exercise-inputs", action='store_true', help="normal game only: start/restart and exercise left/right UART input")
    ap.add_argument("--uart-log", help="save unmodified UART bytes separately from host progress/input annotations")
    args = ap.parse_args()

    data = open(args.bin, "rb").read()
    frame = (b"APP1" + struct.pack("<I", len(data)) + data
             + struct.pack("<I", sum(data) & 0xFFFFFFFF))

    if not args.no_program:
        if not jtag_program(args.bit):
            return 1

    log = bytearray()
    stop = threading.Event()
    holder = [None]

    def reader():
        # 读线程必须能自愈：pyserial 偶尔在 Windows 上抛 ctypes 异常，静默退出会
        # 让人误判成"板子挂住"（之前就吃过这个亏）。异常一律重试并报出来。
        while not stop.is_set():
            p = holder[0]
            if p is None:
                time.sleep(0.05)
                continue
            try:
                b = p.read(4096)
            except Exception as e:
                print("\n[reader] retry after %s" % e, flush=True)
                time.sleep(0.05)
                continue
            if b:
                log.extend(b)
                sys.stdout.write(b.decode("utf-8", "replace"))
                sys.stdout.flush()

    port = connect(log)
    holder[0] = port
    time.sleep(0.3)
    th = threading.Thread(target=reader, daemon=True)
    th.start()

    # Force the loader's UART path and wait for its prompt.
    t0 = time.time()
    while time.time() - t0 < 4.0:
        if holder[0] is None:
            holder[0] = connect(log)
        try:
            holder[0].write(b"R" * 32)
            holder[0].flush()
        except Exception:
            holder[0] = None
        if b"waiting" in bytes(log) or b"loader" in bytes(log):
            break
        time.sleep(0.2)
    time.sleep(0.3)
    print("\nloader seen: %s" % ("yes" if (b"waiting" in bytes(log) or b"loader" in bytes(log)) else "NO"))

    print("sending %s (%d bytes, frame %d)" % (args.bin, len(data), len(frame)))
    # The serial driver paces the bytes at 115200 baud. A 4 ms sleep after
    # every 64 bytes rounds up to a Windows scheduler tick and triples upload
    # time. Track actual accepted bytes; a failed transfer must restart APP1,
    # not skip a chunk (changing a Python for-loop index never retried it).
    offset = 0
    holder[0].write_timeout = 10
    while offset < len(frame):
        n = holder[0].write(frame[offset:offset + 1024])
        if not n:
            raise RuntimeError("UART upload stopped at byte %d" % offset)
        offset += n
    try:
        holder[0].flush()
    except Exception:
        pass
    if args.bg_audit:
        tready=time.monotonic()
        while b'BG_READY' not in log and time.monotonic()-tready<20:
            time.sleep(.1)
        if b'BG_READY' not in log: raise RuntimeError('background audit not ready')
        values=bytes(map(int,args.bg_audit.split(',')))
        if len(values)!=3: raise ValueError('expected features,burst,moving')
        holder[0].write(b'G'+values)
        holder[0].flush()
    if args.perf_config:
        tready=time.monotonic()
        while b'PERF_READY' not in log and time.monotonic()-tready<20:
            time.sleep(.1)
        if b'PERF_READY' not in log: raise RuntimeError('replay not ready')
        values=bytes(map(int,args.perf_config.split(',')))
        if len(values)!=2: raise ValueError('expected extension_mask,dense_only')
        holder[0].write(b'P'+values)
        holder[0].flush()
    deadline=time.monotonic()+args.secs
    next_input=time.monotonic()+8
    input_number=0
    while time.monotonic()<deadline:
        if args.exercise_inputs and time.monotonic()>=next_input:
            recent=bytes(log[-10000:]).decode('utf-8','replace')
            states=re.findall(r'\[rr\] tick \d+ nf \d+ tps \d+ st (\d+)',recent)
            state=int(states[-1]) if states else 0
            command=(b'a' if input_number%2==0 else b'd') if state==1 else b'q'
            holder[0].write(command);holder[0].flush()
            print(f'\n[input-test] state={state} sent={command!r}',flush=True)
            input_number+=1;next_input=time.monotonic()+8
        time.sleep(.2)
    stop.set()
    try:
        holder[0].close()
    except Exception:
        pass

    txt = bytes(log).decode("utf-8", "replace")
    if args.uart_log:
        with open(args.uart_log,'wb') as raw_log:
            raw_log.write(bytes(log))
    print("\n---- uart tail (%d bytes) ----" % len(log))
    print(txt[-3000:])
    return 0


if __name__ == "__main__":
    sys.exit(main())
