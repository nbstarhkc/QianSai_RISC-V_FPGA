"""Listen on the FT4232H VCP ports and log UART bytes until the deadline.

Split from run_on_board.py's capture half: on this machine a held VCP handle
blocks ftdi_pgm from enumerating the FTDI device, so JTAG (re)configuration and
serial listening cannot run at the same time. Leave this running first, then
cold-start the board; the boot banner is a one-shot print, so the port must
already be open when the CPU comes out of reset.
"""
import argparse
import json
import threading
import time
from pathlib import Path

import serial

root = Path(__file__).resolve().parent.parent


def listen(port, baud, deadline, logs, ready):
    log = logs / f'coldboot_{port}.log'
    announced = False
    while time.monotonic() < deadline:
        try:
            with serial.Serial(port, baud, timeout=0.2) as p:
                if not announced:
                    ready.append(port)
                    announced = True
                    print(f'{time.strftime("%H:%M:%S")} {port} open @ {baud}', flush=True)
                else:
                    print(f'{time.strftime("%H:%M:%S")} {port} reopened', flush=True)
                while time.monotonic() < deadline:
                    data = p.read(1024)
                    if data:
                        with open(log, 'ab') as f:
                            f.write(data)
                        print(f'{time.strftime("%H:%M:%S")} {port} +{len(data)}B: '
                              + repr(data[:120].decode("ascii", errors="replace")), flush=True)
        except Exception as exc:
            # Board power cycle drops the FTDI; wait for re-enumeration and reopen.
            print(f'{time.strftime("%H:%M:%S")} {port} dropped: {exc}', flush=True)
            time.sleep(0.5)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--ports', default='COM11,COM12')
    ap.add_argument('--baud', type=int, default=230400)
    ap.add_argument('--minutes', type=float, default=30.0)
    args = ap.parse_args()
    logs = root / 'logs' / time.strftime('coldboot_%Y%m%d_%H%M%S')
    logs.mkdir(parents=True)
    deadline = time.monotonic() + args.minutes * 60
    ready = []
    threads = [threading.Thread(target=listen, args=(port, args.baud, deadline, logs, ready),
                                daemon=True)
               for port in args.ports.split(',')]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    print(f'listening ports: {ready or "NONE"}; logs in {logs}', flush=True)
    (logs / 'listener.json').write_text(json.dumps(
        {'ports_ready': ready, 'baud': args.baud}, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
