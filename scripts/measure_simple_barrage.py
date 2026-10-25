"""Board-only 60-presented-frame sprite-load comparison; never programs Flash.

Load the test firmware first. Scan uses only the hardware backend. Pair resets
the same scene, freezes simulation, then times HW/CPU/HW at unchanged inputs.
No JTAG, screenshots or periodic UART reports run inside a timed window.
"""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import time

import serial

ROOT = Path(__file__).resolve().parent.parent
FIELDS = re.compile(r'(\w+)=([0-9a-f]{8})')


def fields(line):
    return {name: int(value, 16) for name, value in FIELDS.findall(line)}


def records(text, tag, end):
    # report() emits one field per CRLF, not one whole record per line.
    pattern = re.escape(tag) + r'.*?' + re.escape(end) + r'[0-9a-f]{8}'
    return [fields(match.group()) for match in re.finditer(pattern, text, re.S)]


class Board:
    def __init__(self, out, port):
        self.out = out
        self.port = serial.Serial(port, 230400, timeout=.1)
        self.text = ''
        self.actions = []
        self.log = (out / 'uart.log').open('a', encoding='utf-8', newline='\n')

    def pump(self, seconds):
        until = time.monotonic() + seconds
        while time.monotonic() < until:
            data = self.port.read(32768).decode('ascii', errors='replace')
            if data:
                self.text += data
                self.log.write(data)
                self.log.flush()

    def send(self, value):
        self.actions.append({'time': datetime.now().astimezone().isoformat(), 'ascii': value})
        self.port.write(value.encode('ascii'))
        self.port.flush()

    def wait(self, start, tag, complete, timeout):
        until = time.monotonic() + timeout
        while time.monotonic() < until:
            self.pump(.2)
            rows = records(self.text[start:], tag, complete)
            if rows:
                return rows[-1]
        raise RuntimeError('Timed out waiting for ' + tag + ': ' + self.text[-1800:])

    def reset(self, n=64, frozen=False):
        assert 1 <= n <= 512
        delta = n - 64
        adjust = ('}' * (delta // 4) + '>' * (delta % 4)) if delta >= 0 else (
            '{' * (-delta // 4) + '<' * (-delta % 4))
        self.send(':' + adjust + ('|' if frozen else ''))
        self.pump(.4)

    def measure(self, name, backend, timeout=300):
        start = len(self.text)
        self.send(('$' if backend == 0 else '&') + ',')
        result = self.wait(start, 'ACCEPT n=', ' visible=', timeout)
        assert result['sw'] == backend and result['frames'] == 60
        assert result['uf'] == result['axi'] == result['game'] == 0
        elapsed = (result['elapsed_hi'] << 32) + result['elapsed_lo']
        result.update(name=name, elapsed_seconds=elapsed / 1e8,
                      fps_exact=60e8 / elapsed, work_ms=result['work'] / 1e5,
                      peak_ms=result['peak'] / 1e5, engine_ms=result['eng'] / 1e5,
                      pass_60fps=(result['miss'] == 0 and result['work'] <= 1666667))
        print(json.dumps(result, ensure_ascii=False), flush=True)
        return result

    def close(self):
        self.port.close()
        self.log.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--stage', choices=['scan', 'fine', 'limit', 'pair'], required=True)
    ap.add_argument('--enter', action='store_true', help='Application freshly loaded at hall')
    ap.add_argument('--n', type=int, default=64)
    ap.add_argument('--end', type=int)
    ap.add_argument('--repeats', type=int, default=2)
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    board = Board(args.out, args.port)
    results = []
    try:
        board.pump(.2)
        if args.enter:
            board.send('1')
            board.pump(1)
            board.send('0')
            board.pump(.5)
        if args.stage == 'scan':
            for repeat in range(args.repeats):
                board.reset()
                start = len(board.text)
                board.send('5')
                deadline = time.monotonic() + 200
                while time.monotonic() < deadline:
                    board.pump(.2)
                    rows = records(board.text[start:], 'STORMS n=', ' step=')
                    if rows and (rows[-1]['fail'] or rows[-1]['n'] == 512):
                        break
                else:
                    raise RuntimeError('Hardware quantity scan did not finish')
                results.append({'repeat': repeat + 1, 'backend': 'hardware', 'rows': rows})
                print(json.dumps({'repeat': repeat + 1, 'last': rows[-1]}, ensure_ascii=False), flush=True)
                board.pump(.5)
        elif args.stage == 'fine':
            for n in range(args.n, (args.end if args.end is not None else args.n) + 1):
                board.reset(n)
                for repeat in range(args.repeats):
                    results.append(board.measure(f'dynamic_n{n}_repeat{repeat+1}', 0))
        elif args.stage == 'limit':
            def test(n, repeat=1):
                board.reset(n, frozen=True)
                result = board.measure(f'frozen_limit_n{n}_repeat{repeat}', 0)
                assert result['frozen'] == 1 and result['scene_begin'] == result['scene_end']
                results.append(result)
                return result['pass_60fps']
            low, high = 64, 512
            assert test(low), 'Even the baseline population misses 60 FPS'
            if test(high):
                low = high
            else:
                while high - low > 1:
                    middle = (low + high) // 2
                    if test(middle):
                        low = middle
                    else:
                        high = middle
            for repeat in range(2, args.repeats + 2):
                assert test(low, repeat), 'Boundary is unstable; inspect all recorded windows'
            if low < 512:
                for repeat in range(2, args.repeats + 2):
                    assert not test(low + 1, repeat), 'Adjacent count did not reproduce its failure'
            print('FIXED_SCENE_MAX60=' + str(low), flush=True)
        else:
            board.reset(args.n, frozen=True)
            for name, backend in [('frozen_hardware_before', 0), ('frozen_cpu', 1),
                                  ('frozen_hardware_after', 0)]:
                result = board.measure(name, backend)
                assert result['frozen'] == 1 and result['n'] == args.n
                assert result['scene_begin'] == result['scene_end']
                results.append(result)
            hashes = {r['scene_begin'] for r in results}
            assert len(hashes) == 1, 'CPU/HW did not render identical simulation inputs'
        record = {'recorded_at': datetime.now().astimezone().isoformat(), 'stage': args.stage,
                  'application_sha256': hashlib.sha256((ROOT / 'firmware/build/blit.bin').read_bytes()).hexdigest(),
                  'nominal_cpu_hz': 100000000, 'warmup_frames': 10, 'measured_frames': 60,
                  'conditions': {'display': [640, 480], 'gameplay': False, 'weapons': False,
                                 'extra_alpha_key_sprites': 8, 'player_sprites': 1,
                                 'population_limit': 512, 'hardware_only_capacity_search': True},
                  'results': results, 'actions': board.actions}
        (args.out / (args.stage + '_results.json')).write_text(
            json.dumps(record, ensure_ascii=False, indent=2), encoding='utf-8', newline='\n')
    finally:
        board.close()


if __name__ == '__main__':
    main()
