"""Write the application, read it back, and verify Flash -> DDR -> OCR startup.
FPGA configuration is only rewritten when --configuration is explicitly passed.
This tests boot after JTAG configuration, not a physical power cycle.
"""
import argparse
import re
import subprocess
import sys
import threading
import time
import serial
from build_firmware import ROOT, BUILD


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--configuration', action='store_true')
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--baud', type=int, default=230400)
    ap.add_argument('--jtag-clock', type=int, choices=(1000000,3000000,6000000), default=6000000)
    ap.add_argument('--unchanged-status-guard', action='store_true')
    args = ap.parse_args()
    stop, data, failures = threading.Event(), bytearray(), []
    with serial.Serial(args.port, args.baud, timeout=.2) as port:
        port.reset_input_buffer()
        def capture():
            try:
                while not stop.is_set():
                    data.extend(port.read(4096))
            except serial.SerialException as exc:
                failures.append(exc)
        worker = threading.Thread(target=capture)
        worker.start()
        try:
            command = [sys.executable, str(ROOT/'scripts/flash_image.py'),
                       '--jtag-clock', str(args.jtag_clock)]
            if args.configuration:
                command.append('--configuration')
            if args.unchanged_status_guard:
                command.append('--unchanged-status-guard')
            subprocess.run(command, cwd=ROOT, check=True)
            deadline = time.monotonic() + max(45, 20 + (BUILD/'blit.bin').stat().st_size / 80000)
            while time.monotonic() < deadline:
                boot = bytes(data).split(b'FLASH TO DDR bytes=')[-1]
                if b'FLASH TO DDR bytes=' in data and boot.count(b'HW fps=') >= 10:
                    break
                if failures:
                    raise failures[0]
                time.sleep(.2)
        finally:
            stop.set()
            worker.join()
            # Preserve startup/failure evidence even if the programmer raises.
            (ROOT/'logs/flash_boot_uart.log').write_text(
                data.decode('ascii', errors='replace'), encoding='utf-8')
    text = data.decode('ascii', errors='replace')
    boot = text[text.rfind('FLASH TO DDR bytes='):]
    expected = (BUILD/'blit.bin').stat().st_size
    match = re.search(r'FLASH TO DDR bytes=([0-9a-fA-F]{8})', boot)
    required = ('copy24 bad', 'copy20u bad', 'fill24 bad', 'edge worst',
                'edge extra', 'bledge extra', 'blend32 bad', 'blend32 extra')
    checks = all(re.search(r'ST '+tag+r'=00000000', boot) for tag in required)
    errors = [int(n,16) for n in re.findall(r'(?:underflow|axi_errors)=([0-9a-fA-F]{8})', boot)]
    # The launcher reports "GC hub ..." and the Kit reports "HW fps="; either
    # proves the Flash image is executing, so accept whichever screen booted.
    reports = boot.count('HW fps=') + boot.count('GC hub') + boot.count('GC play')
    if (not match or int(match[1],16) != expected or not checks or not errors or max(errors)
            or 'FAIL=' in boot or 'BOOT WAIT=' in text or reports < 10):
        raise RuntimeError('Flash startup did not pass; inspect logs/flash_boot_uart.log')
    print(boot[:1300])
    print(f'PASS: {expected} bytes from Flash, CRC checked by bootloader, all 8 self-tests passed; '
          f'{reports} game/hub reports, no scanout or AXI errors.')


if __name__ == '__main__':
    main()
