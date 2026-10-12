"""wm4 整图分页板测：载固件进 kit 战斗，'%' 抓帧看整图地面 + UART 报告。

用法：python scripts/_wm4_check.py [--no-load]
UART 落 logs/frames/wm4_check.uart.log；抓帧 logs/frames/wm4_{A,B}.bgra。
不写 Flash、不综合。"""
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, load_ddr

ROOT = Path(__file__).resolve().parent.parent
UART = ROOT / 'logs' / 'frames' / 'wm4_check.uart.log'


class Board:
    def __init__(self):
        import serial
        self.port = serial.Serial('COM22', 230400, timeout=0.2)
        self.logf = UART.open('w', encoding='utf-8', errors='replace')

    def close(self):
        self.logf.close()
        self.port.close()

    def send(self, data):
        self.port.write(data.encode('ascii') if isinstance(data, str) else data)
        self.port.flush()

    def read(self, dur):
        end = time.monotonic() + dur
        text = ''
        while time.monotonic() < end:
            chunk = self.port.read(16384).decode('ascii', errors='replace')
            if chunk:
                text += chunk
                self.logf.write(chunk)
                self.logf.flush()
        return text

    def wait(self, marker, timeout=40):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += self.read(0.25)
            if marker in text:
                return text
        raise SystemExit('missing %r ... %r' % (marker, text[-300:]))


def capture(board, name):
    out = ROOT / 'logs' / 'frames' / name
    board.send('%')
    board.wait('GC hold')
    r = subprocess.run(
        [sys.executable, str(ROOT / 'scripts' / 'capture_frame_jtag.py'),
         '--out', str(out.with_suffix('.bmp'))],
        capture_output=True, text=True, errors='replace')
    print('[capture %s] rc=%d' % (name, r.returncode), flush=True)
    if r.returncode:
        raise SystemExit('capture failed: ' + name)
    board.send('f')
    board.read(1.0)
    return out.with_suffix('.bgra')


def main():
    if '--no-load' not in sys.argv:
        load_ddr(image='firmware/build/blit.bin', base=0x00800000,
                 log_path='logs/frames/wm4_load.log')
    board = Board()
    try:
        board.read(1.0)
        for key in ['q', 's', 'f', 's', 'f', 'q']:
            board.send(key)
            time.sleep(0.7)
            if 'GC hub' in board.read(0.5):
                break
        time.sleep(1.0)
        board.read(1.0)
        board.send('1')
        board.wait('GC play kit')
        text = board.read(12.0)          # 地图 SPI 读 + 解压在加载卡期间
        print('[wmap]', [ln for ln in text.splitlines() if 'WMAP' in ln][:4], flush=True)
        for _ in range(4):
            board.send('f')
            time.sleep(1.2)
            board.read(0.6)
        board.send('g')
        time.sleep(0.5)
        board.read(0.4)
        board.send(bytes((ord('*'), 1)))
        t0 = time.monotonic()
        text = ''
        while time.monotonic() - t0 < 30:
            text += board.read(3.0)
            board.send('f')
        board.send(bytes((ord('*'), 0)))
        time.sleep(0.5)
        text += board.read(1.0)
    finally:
        board.close()
    if 'FAIL=' in text:
        print('[!!] FAIL in UART', flush=True)
    fps = re.findall(r'HW fps=([0-9a-fA-F]+)', text)
    print('[reports] HW fps tail=%s' % fps[-8:], flush=True)
    board = Board()
    try:
        capture(board, 'wm4_A')
        time.sleep(2.0)
        board.read(1.0)
        capture(board, 'wm4_B')
    finally:
        board.close()


if __name__ == '__main__':
    main()
