"""Inspect the initialized OCR stack margin after game regression (hub required)."""
import argparse
import json
from pathlib import Path

from jtag_reload import execute
from test_all_games_board import Board, ROOT

BOTTOM, TOP = 0xf9005000, 0xf9007dc0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--out', type=Path, default=ROOT/'logs/rr_fpu32_stack')
    args = ap.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    dump = args.out.with_suffix('.bin').resolve()
    board = Board(args.port, args.out.with_suffix('.uart.log'))
    held = False
    try:
        board.pad(0)
        board.wait('GC hub', 6)
        board.send(b'%')
        board.wait('GC hold')
        held = True
        execute('''set rc [catch {
dump_image {%s} 0x%x %d
echo "MAILBOX [read_memory 0xf9007e00 32 4]"
} why]
resume
if {$rc} {error $why}
shutdown
''' % (dump.as_posix(), BOTTOM, TOP-BOTTOM), args.out.with_suffix('.jtag.log'))
        data = dump.read_bytes()
        assert len(data) == TOP-BOTTOM
        unused = next((i for i in range(0, len(data), 4)
                       if data[i:i+4] != b'\xa5'*4), len(data))
        result = dict(reserved=len(data), used=len(data)-unused, remaining=unused)
        args.out.with_suffix('.json').write_text(json.dumps(result, indent=2)+'\n')
        assert unused >= 1024, result
        assert unused < len(data), 'Stack pattern was never used'
        print('OCR stack PASS:', result)
    finally:
        if held:
            board.send(b' ')
            board.read(0.4)
        board.close()


if __name__ == '__main__':
    main()
