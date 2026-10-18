"""Check the FPGA USB gamepad host on the board (no controller input needed).

Requires the game-center firmware and exclusive COM22 access. Verifies that the
autonomous register page answers PAD2, that the WHEELTEC receiver is enumerated
and delivering input reports, and that its error counter stays zero while the
hub and rRootage run. Physical stick/button operation still needs an operator.
"""
import argparse
import json
from pathlib import Path
import re
import time

from test_all_games_board import Board, ROOT


def counters(text):
    rows = re.findall(r'pad=([0-9a-fA-F]{8})/([0-9a-fA-F]{8})', text)
    return [(int(a, 16), int(b, 16)) for a, b in rows]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/gc_gamepad')
    args = ap.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    result = {}
    board = Board(args.port, args.out.with_suffix('.uart.log'))
    try:
        board.pad(0)
        text = board.wait('GC hub', 15)
        boot = counters(text)
        assert boot, 'hub report did not carry the PAD2 page: ' + text[-400:]
        # The boot report is the only place the PAD2 identity itself is checked.
        bootlog = ROOT / 'logs/dev_boot.log'
        if bootlog.exists():
            boot_text = bootlog.read_text(encoding='utf-8', errors='replace')
            result['boot_pad_id'] = 'usb_pad=00000001' in boot_text
        first = boot[-1][0]
        time.sleep(4)
        text = board.read(3.0)
        rows = counters(text)
        assert rows, 'no second report with gamepad counters: ' + text[-400:]
        last, errors = rows[-1]
        assert ((last - first) & 0xFF) != 0, (first, last)
        assert errors == 0, errors
        result['hub'] = dict(first=first, last=last, errors=errors)
        board.send(b'5')
        board.wait('[rr] ready', 40)
        board.tap('f')
        text = board.read(6.0)
        rows = counters(text)
        assert rows, 'rRootage report did not carry gamepad counters'
        rr_last, rr_errors = rows[-1]
        assert rr_last > last, (last, rr_last)
        assert rr_errors == 0, rr_errors
        result['rrootage'] = dict(reports=rr_last, errors=rr_errors)
        board.exit('rrootage')
        result['status'] = 'PASS'
    except Exception as exc:
        result['status'] = 'FAIL'
        result['error'] = str(exc)
        raise
    finally:
        board.close()
        args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n',
                                                 encoding='utf-8')
    print(json.dumps(result), flush=True)


if __name__ == '__main__':
    main()
