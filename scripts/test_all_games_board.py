"""Exercise all games using the controller's actual held-state protocol.

Requires game-center firmware and exclusive COM22 access. Records UART evidence
and a JSON summary, returns to the hub, and does not write Flash.
"""
import argparse
import json
from pathlib import Path
import re
import time
import serial

ROOT = Path(__file__).resolve().parent.parent


def fields(text, key):
    return [int(v, 16) for v in re.findall(r'\b' + re.escape(key) + r'=([0-9a-fA-F]{8})', text)]


class Board:
    def __init__(self, port, log):
        self.port = serial.Serial(port, 230400, timeout=0.1)
        self.log = log.open('w', encoding='utf-8')

    def close(self):
        self.port.write(b'*\0')
        self.port.flush()
        self.port.close()
        self.log.close()

    def send(self, data):
        self.log.write('\nHOST ' + repr(data) + '\n')
        self.log.flush()
        self.port.write(data)

    def read(self, seconds):
        end = time.monotonic() + seconds
        text = ''
        while time.monotonic() < end:
            chunk = self.port.read(16384).decode('ascii', errors='replace')
            text += chunk
            self.log.write(chunk)
        self.log.flush()
        if re.search(r'FAIL[=:]|SYS_die|dead0001', text, re.I):
            raise AssertionError('Firmware fault, see UART log')
        for key in ('underflow', 'axi', 'axi_errors', 'UF', 'SERR'):
            assert not any(fields(text, key)), (key, fields(text, key))
        return text

    def wait(self, marker, timeout=15):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += self.read(0.25)
            if marker in text:
                return text
        raise AssertionError(f'Missing {marker!r}: {text[-500:]}')

    def pad(self, mask):
        self.send(bytes((ord('*'), mask)))

    def tap(self, key):
        self.send(key.encode('ascii'))
        return self.read(0.35)

    def sample(self, key, seconds=2.4):
        text = self.read(seconds)
        values = fields(text, key)
        assert values, (key, text[-400:])
        return values[-1]

    def kit_hub(self):
        back = {0:'q', 1:'q', 2:'q', 3:'q', 4:'q', 5:'f', 6:'f',
                7:'sf', 8:'f', 9:'f', 10:'sf'}
        self.pad(0)
        for _ in range(20):
            text = self.read(1.3)
            if 'GC hub' in text:
                return
            scenes = fields(text, 'scene')
            assert scenes, text[-300:]
            for key in back[scenes[-1]]:
                response = self.tap(key)
                if 'GC hub' in response:
                    return
        raise AssertionError('Kit did not return to the hub')

    def exit(self, game):
        self.pad(0)
        if game == 'kit':
            self.kit_hub()
        else:
            self.send(b'q')
            self.wait('GC hub')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--out', type=Path, default=ROOT / 'logs/gc_controls_20260920')
    args = ap.parse_args()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    result = {}
    board = Board(args.port, args.out.with_suffix('.uart.log'))
    try:
        board.pad(0)
        board.wait('GC hub', 6)
        for game, key in (('shmup', '2'), ('qb', '3'), ('ecs', '4'), ('rrootage','5'), ('kit', '1')):
            print('Testing', game, flush=True)
            board.send(key.encode())
            board.wait('GC play ' + game)
            if game == 'shmup':
                board.pad(2 | 16)
                right = board.sample('sh_x')
                board.pad(1 | 16)
                left = board.sample('sh_x')
                board.pad(16)
                bullets = board.sample('sh_bullets')
                assert right > left and bullets > 0, (right, left, bullets)
                result[game] = dict(right=right, left=left, bullets=bullets)
                board.tap('r')
            elif game == 'qb':
                board.read(5.0)
                board.tap('f')
                board.read(1.0)
                board.pad(2 | 4)
                pad = board.sample('qb_pad')
                assert pad == 9, pad
                board.pad(32)
                paused1 = board.sample('qb_map')
                paused2 = board.sample('qb_map')
                assert paused1 == paused2, (paused1, paused2)
                board.pad(0)
                board.read(0.2)
                board.pad(32)
                board.read(0.2)
                board.pad(0)
                resumed = board.sample('qb_map')
                assert (resumed & 0xffff) > (paused2 & 0xffff), (paused2, resumed)
                result[game] = dict(held_pad=pad, paused=paused2, resumed=resumed)
            elif game == 'ecs':
                board.tap('f')
                positions = []
                for mask in (2, 8, 1, 4):
                    board.pad(mask)
                    text = board.read(2.4)
                    xs, ys = fields(text, 'px'), fields(text, 'py')
                    assert xs and ys, text[-300:]
                    positions.append([xs[-1], ys[-1]])
                    if 2 in fields(text, 'st'):
                        board.pad(0)
                        board.tap('f')
                assert len({tuple(p) for p in positions}) > 1, positions
                board.pad(0)
                board.tap('r')
                result[game] = dict(positions=positions)
            elif game == 'rrootage':
                board.wait('[rr] ready',30)
                board.tap('f')
                def rr_sample(seconds=3.5):
                    text=board.read(seconds)
                    rows=[dict((k,int(v)) for k,v in re.findall(r'(\w+)=(-?\d+)',line))
                          for line in text.splitlines() if line.startswith('RR frame=')]
                    assert rows,text[-500:]
                    return rows[-1]
                board.pad(2|16);right=rr_sample()
                board.tap('r');board.pad(1|16);left=rr_sample()
                assert right['x']>left['x'] and right['laser']>0 and left['laser']>0,(right,left)
                board.pad(0);stopped1=rr_sample();stopped2=rr_sample()
                assert stopped1['x']==stopped2['x'],(stopped1,stopped2)
                title_response=board.tap('t')
                dual=re.search(r'\[rr\] dual_sample=(\d+)',title_response)
                if dual and dual[1]=='0':
                    restored=board.tap('t')
                    assert '[rr] dual_sample=1' in restored,restored
                modes=[]
                for expected in (1,2,3,4,0):
                    board.tap('k');sample=rr_sample()
                    assert sample['mode']==expected and sample['status']==0,sample
                    modes.append(sample['mode'])
                result[game]=dict(held_x=[right['x'],left['x']],laser=right['laser'],release=True,modes=modes)
            else:
                for _ in range(3):
                    board.tap('f')
                board.pad(2)
                first = board.sample('px', 1.3)
                second = board.sample('px', 1.3)
                assert second > first, (first, second)
                board.pad(0)
                board.tap('q')
                assert board.sample('scene', 1.3) == 7
                board.tap('f')
                assert board.sample('scene', 1.3) == 4
                result[game] = dict(held_x=[first, second], pause_resume=True)
            board.exit(game)
            board.send(key.encode())
            board.wait('GC play ' + game)
            if game=='rrootage':board.wait('[rr] ready',30)
            board.read(0.7)
            board.exit(game)
            result[game]['reentry'] = True
            print(game, 'PASS', result[game], flush=True)
        result['status'] = 'PASS'
    except Exception as exc:
        result['status'] = 'FAIL'
        result['error'] = str(exc)
        raise
    finally:
        board.close()
        args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print('All games returned to the hub; UART released.', flush=True)


if __name__ == '__main__':
    main()
