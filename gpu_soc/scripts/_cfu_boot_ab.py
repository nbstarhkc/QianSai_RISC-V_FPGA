"""Single-variable A/B: does the CFU bitstream break boot or the trampoline?

Both bitstreams share the same ip/soc OCR init data, so the only difference is
the netlist. For each arm we program the SRAM, capture the UART, then read the
state before and after loading the cache-flush trampoline:

  stage 1  PC / trampoline marker / OCR at 0xf9001000 / DDR app header
  stage 2  load_image reload.bin -> read it back -> resume -> read PC + marker

Stage 2 separates "OCR write path is broken" from "the trampoline runs but the
CPU never gets there".
"""
import argparse
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
os.chdir(ROOT)
sys.path.insert(0, str(ROOT / 'scripts'))

import serial  # noqa: E402
from jtag_reload import execute  # noqa: E402
from build_firmware import BUILD  # noqa: E402

EFINITY = Path(os.environ['EFINITY_HOME'])
PGM = EFINITY / 'pgm/bin/ftdi_pgm.bat'
SETUP = EFINITY / 'bin/setup.bat'
PROFILE = 'Generic Board Profile Using FT4232H'

ARMS = {
    'prog': ROOT / 'logs/riscv_hdmi_prog.bit',
    'spc1': ROOT / 'logs/riscv_hdmi_spc1.bit',
    'spc1b': ROOT / 'logs/riscv_hdmi_spc1b.bit',
}


def _cmd(args):
    """Run one ftdi_pgm invocation.

    ftdi_pgm.bat only works with the environment that bin/setup.bat exports, and
    cmd.exe needs backslashes in command position plus `call` rather than a bare
    quoted path.  Building the command line through subprocess's list form does
    not work here: list2cmdline escapes the inner quotes as \\", which cmd.exe
    passes through verbatim, so argparse silently never sees the real flags.
    Write the whole line to a .cmd file instead and let cmd parse it.
    """
    quoted = []
    for a in args[1:]:
        if a.startswith('-') or '://' in a or ' ' in a:
            quoted.append('"%s"' % a)
        else:
            quoted.append('"%s"' % os.path.normpath(a))
    script = ROOT / 'logs/_cfu_ab_cmd.cmd'
    script.write_text(
        '@echo off\r\n'
        'call %s >nul 2>&1\r\n'
        'call %s %s\r\n' % (os.path.normpath(str(SETUP)),
                            os.path.normpath(args[0]), ' '.join(quoted)),
        encoding='ascii')
    res = subprocess.run(['cmd', '/d', '/c', str(script)],
                         capture_output=True, text=True, errors='replace',
                         timeout=300)
    return res.stdout + res.stderr


def find_url():
    out = _cmd([str(PGM), '--list_usb'])
    (ROOT / 'logs/cfu_ab_usb.log').write_text(out, encoding='utf-8')
    # The tool prints several url[] entries (one per channel); channel B is /2.
    urls = re.findall(r'url\[\d+\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', out)
    if not urls:
        urls = re.findall(r'(ftdi://0x0403:0x6011:[^\s]+/2)', out)
    if not urls:
        raise SystemExit('no FT4232H channel B in --list_usb output:\n' + out[-2000:])
    return urls[0]


def program(bit, url, port, seconds):
    """Program the SRAM over JTAG while capturing the UART."""
    stop = threading.Event()
    chunks = []
    with serial.Serial(port, 230400, timeout=0.2) as ser:
        def capture():
            while not stop.is_set():
                data = ser.read(1024)
                if data:
                    chunks.append(data)
        worker = threading.Thread(target=capture)
        worker.start()
        try:
            log = _cmd([str(PGM), str(bit), '-m', 'jtag', '--url', url,
                        '--board_profile', PROFILE, '--jtag_clock_freq', '6000000'])
            (ROOT / 'logs/cfu_ab_pgm.log').write_text(log, encoding='utf-8')
            if 'finished with JTAG programming' not in log:
                raise SystemExit('JTAG programming did not confirm success:\n' + log[-2000:])
            time.sleep(seconds)
        finally:
            stop.set()
            worker.join()
    return b''.join(chunks).decode('ascii', errors='replace')


STAGE1 = '''
halt
echo "PC_AFTER_BOOT: [reg pc]"
echo "MARKER_BOOT: [read_memory 0xf9007e00 32 1]"
echo "OCR_1000: [read_memory 0xf9001000 32 8]"
echo "DDR_APP: [read_memory 0x00800000 32 4]"
echo "VID_ST: [read_memory 0xf8100104 32 1]"
shutdown
'''

STAGE2 = '''
halt
load_image {%s} 0xf9001000 bin
echo "OCR_WRITTEN: [read_memory 0xf9001000 32 8]"
echo "PC_BEFORE_RESUME: [reg pc]"
resume 0xf9001000
sleep 10
halt
echo "PC_AFTER_TRAMP: [reg pc]"
echo "MARKER_TRAMP: [read_memory 0xf9007e00 32 1]"
echo "OCR_AFTER: [read_memory 0xf9001000 32 8]"
shutdown
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM11')
    ap.add_argument('--seconds', type=float, default=4.0)
    ap.add_argument('--arm', choices=sorted(ARMS), action='append')
    ap.add_argument('--program', action='store_true',
                    help='program the SRAM and stop; skip the read-only stages')
    ap.add_argument('--load', action='store_true',
                    help='after programming, load the DDR image and launch it')
    args = ap.parse_args()
    arms = args.arm or sorted(ARMS)
    url = find_url()
    print('URL:', url, flush=True)
    tramp = (BUILD / 'reload.bin').as_posix()
    print('trampoline:', tramp, Path(tramp).stat().st_size, 'bytes', flush=True)
    for arm in arms:
        bit = ARMS[arm]
        print('\n===== ARM %s : %s (%d bytes) =====' % (arm, bit.name, bit.stat().st_size), flush=True)
        uart = program(bit, url, args.port, args.seconds)
        (ROOT / ('logs/cfu_ab_uart_%s.log' % arm)).write_text(uart, encoding='utf-8')
        print('--- UART ---', flush=True)
        print(uart.replace('\r', ''), flush=True)
        if args.load:
            import load_ddr_robust
            print('--- load DDR ---', flush=True)
            if load_ddr_robust.main():
                raise SystemExit('DDR load failed for arm ' + arm)
            print('--- launch ---', flush=True)
            import launch_app  # noqa: F401  (module runs the trampoline + resume)
        if args.program or args.load:
            continue
        print('--- stage 1 (read-only) ---', flush=True)
        try:
            print(execute(STAGE1, ROOT / ('logs/cfu_ab_s1_%s.log' % arm), timeout=60), flush=True)
        except Exception as exc:  # noqa: BLE001
            print('STAGE1 FAILED:', str(exc)[-1200:], flush=True)
        print('--- stage 2 (trampoline) ---', flush=True)
        try:
            print(execute(STAGE2 % tramp, ROOT / ('logs/cfu_ab_s2_%s.log' % arm), timeout=90), flush=True)
        except Exception as exc:  # noqa: BLE001
            print('STAGE2 FAILED:', str(exc)[-1200:], flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
