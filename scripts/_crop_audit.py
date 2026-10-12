"""kit crop 盒审计：冻结 demo B@384 上 g_sp_kit=0/1 逐像素对拍。

用法（Efinity python，setup.bat 环境）：python scripts/_crop_audit.py
流程：hub → kit 战斗 → b（冻结 384 敌人）→ '%' 抓 A → 释放+切 g_sp_kit=1 →
'%' 抓 B → 还原并回 hub → scripts/_cmpframe.py 对比 A/B。
判据：世界区 0 差异（允许 HUD 帧率数字字形）；front 指针必须变化（证明重绘过）；
wbody 应随 op9 切换下降（证明开关真的生效——否则 0 差异是假通过）。
不写 Flash、不综合。
"""
import re
import subprocess
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
PORT, BAUD = 'COM26', 230400  # exp branch: board re-enumerated
AUDIT = ROOT / 'logs' / 'audit' / 'crop20260929'
DEPTH = None  # set via --depth N (mux pool depth probe)


class Board:
    def __init__(self):
        self.port = serial.Serial(PORT, BAUD, timeout=0.2)

    def close(self):
        self.port.close()

    def send(self, data):
        if isinstance(data, str):
            data = data.encode('ascii')
        self.port.write(data)
        self.port.flush()

    def read(self, seconds):
        end = time.monotonic() + seconds
        text = ''
        while time.monotonic() < end:
            chunk = self.port.read(16384).decode('ascii', errors='replace')
            if chunk:
                text += chunk
                sys.stdout.write(chunk)
                sys.stdout.flush()
        return text

    def wait(self, marker, timeout=25):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += self.read(0.25)
            if marker in text:
                return text
        raise SystemExit('missing %r ... %r' % (marker, text[-400:]))

    def tap(self, key, wait=0.5):
        self.send(key)
        return self.read(wait)

    def fields(self, text, key):
        return [int(v, 16) for v in re.findall(r'\b' + key + r'=([0-9a-fA-F]{8})', text)]


def capture(out):
    out.parent.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(
        [sys.executable, str(ROOT / 'scripts' / 'capture_frame_jtag.py'), '--out', str(out)],
        capture_output=True, text=True, errors='replace')
    tail = (r.stdout or '')[-1500:] + (r.stderr or '')[-800:]
    print('[capture %s]\n%s' % (out.name, tail), flush=True)
    if r.returncode:
        raise SystemExit('capture failed: ' + str(out))
    # OpenOCD echo may land on stderr or the merged jtag.log, not python stdout
    m = re.search(r'Capture front=(0x[0-9a-f]+)', (r.stdout or '') + (r.stderr or ''))
    if not m:
        jlog = out.with_suffix('.jtag.log')
        if jlog.exists():
            m = re.search(r'Capture front=(0x[0-9a-f]+)', jlog.read_text(errors='replace'))
    return m.group(1) if m else '?'


def back_to_hub(board):
    back = {0: 'q', 1: 'q', 2: 'q', 3: 'q', 4: 'q', 5: 'f', 6: 'f',
            7: 'sf', 8: 'f', 9: 'f', 10: 'sf'}
    board.send(b'*\x00')
    for _ in range(20):
        text = board.read(1.2)
        if 'GC hub' in text:
            return
        scenes = board.fields(text, 'scene')
        if not scenes:
            continue
        for key in back.get(scenes[-1], 'q'):
            if 'GC hub' in board.tap(key, 0.6):
                return
    raise SystemExit('did not reach hub')


def main():
    import sys as _s
    global DEPTH
    if '--depth' in _s.argv:
        DEPTH = int(_s.argv[_s.argv.index('--depth') + 1])
    board = Board()
    try:
        board.read(0.5)
        board.send('1')
        board.wait('GC play kit')
        for _ in range(3):
            board.tap('f', 0.7)
        board.tap('b', 0.7)                     # 冻结 384 敌人 demo B
        t = board.read(3.0)
        print('\n[pre] enemies=%s wbody=%s' % (
            board.fields(t, 'enemies')[-3:], board.fields(t, 'wbody')[-3:]), flush=True)
        if not board.fields(t, 'enemies'):
            raise SystemExit('demo B not running (no enemies= report)')
# A：g_sp_kit=0（CPU enemy_identity 路径）
        board.send('%')
        board.wait('GC hold')
        fa = capture(AUDIT / 'crop_kit_a')
        print('\n[A] front=%s' % fa, flush=True)

        # 释放 hold（按键被 hold 环消费）→ 切 g_sp_kit=1 → 等重绘
        board.send('2')
        board.read(0.8)
        board.send('2')
        t2 = board.read(2.2)
        wb = board.fields(t2, 'wbody')
        print('\n[post-toggle] wbody=%s' % wb[-6:], flush=True)

        board.send('%')
        board.wait('GC hold')
        fb = capture(AUDIT / 'crop_kit_b')
        print('\n[B] front=%s' % fb, flush=True)

        # 还原 g_sp_kit=0 并回大厅
        board.send('2')
        board.read(0.6)
        board.send('2')
        board.read(0.6)
        board.tap('r', 1.0)                     # 退出 demo 回正式战斗
        back_to_hub(board)
        t3 = board.read(1.5)
        print('\n[restore] underflow=%s axi=%s' % (
            board.fields(t3, 'underflow')[-2:], board.fields(t3, 'axi')[-2:]), flush=True)
    finally:
        board.close()

    if fa == fb:
        print('WARN: front pointer identical A/B — 重绘未证明（审计不可信）', flush=True)
    r = subprocess.run(
        [sys.executable, str(ROOT / 'scripts' / '_cmpframe.py'),
         str(AUDIT / 'crop_kit_a.bgra'), str(AUDIT / 'crop_kit_b.bgra')],
        capture_output=True, text=True, errors='replace')
    print('[cmpframe]\n' + (r.stdout or '') + (r.stderr or ''), flush=True)


if __name__ == '__main__':
    main()
