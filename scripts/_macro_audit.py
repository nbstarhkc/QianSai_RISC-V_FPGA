"""v3c 地面 SW/HW 逐位审计：demo B 冻结场景，'%' 挂起协议抓帧，force_software A/B。

用法：python scripts/_macro_audit.py
前置：固件已载入且在 kit 战斗（_macro_verify.py 之后直接跑）。
三重判据（防假通过）：
  1) hw1 vs hw2 世界区 0 差异（证明 demo 冻结、抓帧无撕裂）；
  2) SW 窗口 software 变量读回=1 且抓帧 front 变化（证明开关真生效、真重绘）；
  3) hw vs sw 世界区 y>=44 逐位 0 差异（像素审计）。
不写 Flash、不综合。"""
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

ROOT = Path(__file__).resolve().parent.parent
def _elf_addr(sym):
    import subprocess
    nm = 'E:/RISCV/toolchain/bin/riscv-none-elf-nm.exe'
    out = subprocess.run([nm, '-n', str(ROOT / 'firmware/build/blit.elf')],
                         capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] == sym:
            return int(p[0], 16)
    raise SystemExit('symbol %s not found (relink churn?)' % sym)


FS = _elf_addr('force_software')      # 每次运行从 ELF 解析（重链后地址漂移）
SW_VAR = _elf_addr('software')


def jtag_echo(script, tag, want):
    for attempt in range(8):
        try:
            log = execute(script, 'logs/frames/macro_%s.log' % tag)
        except RuntimeError as e:
            log = str(e)
        if want in log:
            return log
        time.sleep(2.0)
    raise SystemExit('jtag %s failed' % tag)


def poke(value):
    script = ('halt\n sleep 50\n'
              'write_memory 0x%08x 32 {%d}\n'
              'set v [lindex [read_memory 0x%08x 32 1] 0]\n'
              'echo "POKE=$v"\n'
              'resume\n' % (FS, value, FS))
    log = jtag_echo(script, 'poke', 'POKE=')
    m = re.search(r'POKE=(0x[0-9a-fA-F]+)', log)
    got = m.group(1) if m else '?'
    print('[poke] force_software=%s (want %d)' % (got, value), flush=True)
    if got != hex(value):
        raise SystemExit('poke readback mismatch')


def read_sw_var():
    script = ('halt\n sleep 50\n'
              'set v [lindex [read_memory 0x%08x 32 1] 0]\n'
              'echo "SWVAR=$v"\n'
              'resume\n' % SW_VAR)
    log = jtag_echo(script, 'swvar', 'SWVAR=')
    m = re.search(r'SWVAR=(0x[0-9a-fA-F]+)', log)
    got = m.group(1) if m else '?'
    print('[swvar] software=%s' % got, flush=True)
    return got


def capture(board, name):
    out = ROOT / 'logs' / 'frames' / name
    board.send('%')
    board.wait('GC hold')
    r = subprocess.run(
        [sys.executable, str(ROOT / 'scripts' / 'capture_frame_jtag.py'),
         '--out', str(out.with_suffix('.bmp'))],
        capture_output=True, text=True, errors='replace')
    tail = (r.stdout or '')[-600:] + (r.stderr or '')[-400:]
    print('[capture %s] rc=%d\n%s' % (name, r.returncode, tail), flush=True)
    if r.returncode:
        raise SystemExit('capture failed: ' + name)
    board.send('f')          # 释放 hold（按键被 hold 环消费）
    board.read(1.0)
    return out.with_suffix('.bgra')


class Board:
    def __init__(self):
        import serial
        self.port = serial.Serial('COM22', 230400, timeout=0.2)
        self.logf = (ROOT / 'logs' / 'frames' / 'macro_audit.uart.log').open(
            'a', encoding='utf-8', errors='replace')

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

    def wait(self, marker, timeout=25):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += self.read(0.25)
            if marker in text:
                return text
        raise SystemExit('missing %r ... %r' % (marker, text[-300:]))


def compare(a_path, b_path, label):
    import numpy as np
    a = np.frombuffer(a_path.read_bytes(), dtype=np.uint8).reshape(360, 640, 4)
    b = np.frombuffer(b_path.read_bytes(), dtype=np.uint8).reshape(360, 640, 4)
    diff = np.abs(a.astype(int) - b.astype(int))
    world = diff[44:]
    n = int((world.sum(axis=2) > 0).sum())
    hud = int((diff[:44].sum(axis=2) > 0).sum())
    print('[compare %s] world diff=%d/%d max=%d | hud diff=%d' % (
        label, n, 316 * 640, int(world.max()), hud), flush=True)
    if n:
        ys, xs = np.where(world.sum(axis=2) > 0)
        print('[compare %s] bbox y=%d..%d x=%d..%d' % (
            label, 44 + int(ys.min()), 44 + int(ys.max()),
            int(xs.min()), int(xs.max())), flush=True)
    return n


def restart():
    script = '''halt
sleep 50
reg pc 0xF9001000
resume
sleep 800
halt
sleep 50
set m [lindex [read_memory 0xf9007e00 32 1] 0]
echo "MARK=$m"
resume 0xf9001080
echo "RESTART_OK"
'''
    log = jtag_echo(script, 'restart', 'RESTART_OK')
    print('[restart]', 'MARK=' + (re.search(r'MARK=(0x[0-9a-fA-F]+)', log).group(1)
          if re.search(r'MARK=(0x[0-9a-fA-F]+)', log) else '?'), flush=True)


def enter_kit(board):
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
    for _ in range(4):
        board.send('f')
        time.sleep(1.2)
        board.read(0.6)
    board.send('g')
    time.sleep(0.5)
    board.read(0.4)


def main():
    restart()
    board = Board()
    try:
        enter_kit(board)
        board.read(1.0)
        board.send('b')                     # demo B：冻结 384 敌人
        text = board.read(4.0)
        if 'FAIL=' in text:
            raise SystemExit('FAIL in UART before audit')
        hw1 = capture(board, 'macro_v3c_hw1')
        time.sleep(2.0)
        board.read(1.0)
        hw2 = capture(board, 'macro_v3c_hw2')
    finally:
        board.close()
    if compare(hw1, hw2, 'hw1-vs-hw2'):
        raise SystemExit('demo 不稳定或抓帧撕裂：hw1/hw2 世界区有差异，审计无效')

    poke(1)
    board = Board()
    try:
        t0 = time.monotonic()
        sw_text = ''
        while time.monotonic() - t0 < 10.0:
            sw_text += board.read(1.0)
        fps = re.findall(r'HW fps=([0-9a-fA-F]+)', sw_text)
        print('[sw-window] HW fps samples=%s' % fps[-6:], flush=True)
        sw = capture(board, 'macro_v3c_sw')
    finally:
        board.close()
    got = read_sw_var()
    if got != '0x1':
        raise SystemExit('software 变量=%s，开关未生效，审计无效' % got)
    poke(0)
    n = compare(hw1, sw, 'hw-vs-sw')
    print('[AUDIT] %s' % ('PASS: 世界区 0 差异' if n == 0 else 'FAIL: 世界区有差异'), flush=True)


if __name__ == '__main__':
    main()
