# Keyboard window for Survivors Roguelike Kit on the board - INPUT ONLY, no image uplink.
#
# The game is watched on the HDMI monitor; this window's only job is to make the
# keyboard work like a game controller. It polls the real held key state and streams
# it to the firmware as a direction mask, so movement is smooth (the OS key-repeat
# gives one step then a pause, which felt bad in the terminal).
#
# Key state is polled only while THIS window has focus, so the window doubles as the
# focus gate: clicks and typing inside the window drive the game and cannot leak to
# the terminal.
#
# Usage:
#   python scripts/board_window.py                # or just double-click Play.bat
#   python scripts/board_window.py --load         # JTAG-load the bitstream first
#
# Keys:
#   W A S D / arrows   move (held)
#   F or SPACE         confirm the level-up draft
#   R                  restart the run
#   T                  toggle HW / SW rendering (the on-screen fps comparison)
#   O                  toggle autopilot (default OFF - you drive)
#   C                  cycle engine burst cap (32/64/128/256)
#   P                  request a full-res dump + audit on the board (verification)
#   ESC                quit
import argparse
import ctypes
import os
import re
import subprocess
import threading
import time
from pathlib import Path

root = Path(__file__).resolve().parent.parent
os.chdir(root)
efinity_home = os.environ.get('EFINITY_HOME')

ap = argparse.ArgumentParser(description=__doc__,
                             formatter_class=argparse.RawDescriptionHelpFormatter)
ap.add_argument('--port', default='COM22')
ap.add_argument('--baud', type=int, default=230400)
ap.add_argument('--load', action='store_true', help='JTAG-program outflow/riscv_hdmi.bit first')
args = ap.parse_args()

import serial

try:
    import tkinter as tk
except ImportError:
    raise SystemExit('缺少 tkinter，请使用包含 Tcl/Tk 的 Python 安装版本。')


def jtag_load():
    if not efinity_home:
        raise SystemExit('尚未设置 EFINITY_HOME 环境变量。')
    bit = root / 'outflow' / 'riscv_hdmi.bit'
    if not bit.exists():
        raise SystemExit('找不到 FPGA 配置文件：' + str(bit))
    pgm = os.path.normpath(str(Path(efinity_home) / 'pgm' / 'bin' / 'ftdi_pgm.bat'))
    targets = subprocess.run(['cmd', '/d', '/c', pgm, '--list_usb'],
                             capture_output=True, text=True).stdout
    urls = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', targets)
    if len(urls) != 1:
        raise SystemExit('需要一个 FT4232H JTAG 通道，当前检测到：%r' % urls)
    print('正在加载 FPGA 配置：', bit, flush=True)
    out = subprocess.run(['cmd', '/d', '/c', pgm, str(bit), '-m', 'jtag', '--url', urls[0],
                          '--board_profile', 'Generic Board Profile Using FT4232H',
                          '--jtag_clock_freq', '6000000'],
                         capture_output=True, text=True).stdout
    if 'finished with JTAG programming' not in out:
        raise SystemExit('JTAG 加载失败：\n' + out)
    print('FPGA 配置加载完成。', flush=True)


class Link:
    """Serial link with a writer thread, so the UI thread never blocks on the port.

    The board may also print log lines; a small reader thread drains them purely so
    the OS receive buffer cannot fill and stall the board.
    """

    def __init__(self, port, baud):
        self.port = serial.Serial(port, baud, timeout=0.05, write_timeout=1.0)
        self.lock = threading.Lock()
        self.tx = []
        self.stop = False
        self.lines = []
        self.rx_drained = 0
        threading.Thread(target=self._writer, daemon=True).start()
        threading.Thread(target=self._reader, daemon=True).start()

    def send(self, data: bytes):
        with self.lock:
            self.tx.append(data)

    def _writer(self):
        while not self.stop:
            with self.lock:
                pending, self.tx = self.tx, []
            for chunk in pending:
                try:
                    self.port.write(chunk)
                except Exception:
                    pass
            if not pending:
                time.sleep(0.004)

    def _reader(self):
        buf = bytearray()
        while not self.stop:
            try:
                d = self.port.read(4096)
            except Exception:
                time.sleep(0.2)
                continue
            if not d:
                continue
            self.rx_drained += len(d)
            buf += d
            while b'\n' in buf:
                line, _, rest = buf.partition(b'\n')
                buf = bytearray(rest)
                s = line.decode('ascii', errors='replace').replace('\r', '').strip()
                if s:
                    self.lines.append(s)
                    del self.lines[:-40]

    def pop_line(self):
        with self.lock:
            if self.lines:
                s = self.lines[-1]
                self.lines = []
                return s
        return ''

    def close(self):
        self.stop = True
        try:
            self.port.close()
        except Exception:
            pass


class Window:
    def __init__(self, link: Link):
        self.link = link
        self.last_mask = -1
        self.last_state_send = 0.0
        self.last_down = {}
        self.status = '正在连接'
        self.sent = 0
        # Win32 bindings. The restypes MUST be declared: HWND is a pointer, so the
        # default c_int return truncates it on 64-bit and no comparison would ever
        # match. This was one of the two reasons the window always said "not focused".
        self.u = ctypes.windll.user32
        self.k = ctypes.windll.kernel32
        self.u.GetForegroundWindow.restype = ctypes.c_void_p
        self.u.GetAncestor.argtypes = [ctypes.c_void_p, ctypes.c_uint]
        self.u.GetAncestor.restype = ctypes.c_void_p
        self.u.GetWindowThreadProcessId.argtypes = [ctypes.c_void_p,
                                                    ctypes.POINTER(ctypes.c_ulong)]
        self.GA_ROOT = 2
        self.pid = os.getpid()

        self.root = tk.Tk()
        self.root.title('游戏中心：键盘控制')
        self.root.geometry('+40+40')
        self.root.configure(bg='#0b1218')
        # Red border while focused: unmistakable confirmation that keys are live.
        self.frame = tk.Frame(self.root, bg='#303840', padx=2, pady=2)
        self.frame.pack(fill='both', expand=True)
        self.inner = tk.Frame(self.frame, bg='#0b1218', padx=18, pady=14)
        self.inner.pack(fill='both', expand=True)

        tk.Label(self.inner, text='游戏中心 · 键盘控制', bg='#0b1218', fg='#7fe0a0',
                 font=('Microsoft YaHei UI', 15, 'bold')).pack(anchor='w')
        self.foc = tk.Label(self.inner, text='', bg='#0b1218', fg='#ffd060',
                            font=('Microsoft YaHei UI', 11, 'bold'))
        self.foc.pack(anchor='w', pady=(2, 10))

        tk.Label(self.inner, justify='left', anchor='w', bg='#0b1218', fg='#c8d8e8',
                 font=('Microsoft YaHei UI', 10),
                 text='请在 HDMI 显示器上观看游戏画面。\n\n'
                      'W A S D / 方向键    移动角色、选择菜单\n'
                      'F / 空格 / J            确认、持续攻击\n'
                      'K / X                      副键、量子爆破暂停\n'
                      '1 / 2 / 3 / 4 / 5        大厅快速启动\n'
                      'Q                           暂停游戏、返回\n'
                      'R                           重新开始本局\n'
                      'T                            切换硬件 / 软件绘制\n'
                      'O                           切换自动移动\n'
                      'ESC                       关闭控制窗口').pack(anchor='w')

        # The direction readout uses ARROWS, never letters. It once said "U"/"R" for
        # up/right, which reads as if the key had been swapped (R is also the firmware's
        # restart key), so it looked like pressing D was turning into R.
        self.dir = tk.Label(self.inner, text='', bg='#0b1218', fg='#80c0ff',
                            font=('Consolas', 13, 'bold'))
        self.dir.pack(anchor='w', pady=(10, 0))
        self.dbg = tk.Label(self.inner, text='', bg='#0b1218', fg='#608078',
                            font=('Consolas', 8))
        # Raw window handles are kept for diagnosis, outside the play UI.
        self.log = tk.Label(self.inner, text='', bg='#0b1218', fg='#78a890',
                            font=('Consolas', 8), wraplength=430, justify='left')
        # UART diagnostics are drained in the background.

        self.root.bind('<Escape>', lambda e: self.quit())
        self.root.protocol('WM_DELETE_WINDOW', self.quit)

        # vk code -> direction bit; vk code -> byte to tap
        self.masks = [((0x41, 0x25), 1),   # A / Left
                      ((0x44, 0x27), 2),   # D / Right
                      ((0x57, 0x26), 4),   # W / Up
                      ((0x53, 0x28), 8),   # S / Down
                      ((0x46, 0x20, 0x4A), 16),  # F / Space / J
                      ((0x4B, 0x58), 32)]        # K / X
        # Parallel labels: the key name plus the direction arrow it drives.
        self.mask_labels = ['A  <-', 'D  ->', 'W  ^', 'S  v', 'F / FIRE', 'K / X']
        self.taps = [(0x52, b'r'), (0x54, b't'),
                     (0x4F, b'o'), (0x43, b'c'), (0x50, b'P'), (0x51, b'q')]
        self.taps += [(0x30 + n, str(n).encode('ascii')) for n in range(1, 6)]
        # Bring ourselves to the front once the window is mapped, so a double-click
        # on Play.bat lands ready to play instead of "not focused until you click".
        self.root.after(120, self.steal_focus)
        self._tick()

    def _fg(self):
        return self.u.GetForegroundWindow()

    def _fg_pid(self):
        h = self._fg()
        if not h:
            return 0
        p = ctypes.c_ulong(0)
        self.u.GetWindowThreadProcessId(h, ctypes.byref(p))
        return p.value

    def steal_focus(self):
        """Reliably activate this window.

        A process may not call SetForegroundWindow successfully unless it owns the
        foreground window, but attaching our input queue to the current foreground
        thread's queue lifts that restriction for the duration. Without this, a
        window launched by double-click often comes up unfocused."""
        try:
            hwnd = self.root_hwnd()
            tgt = self._fg()
            other = self.u.GetWindowThreadProcessId(tgt, None)
            me = self.k.GetCurrentThreadId()
            self.u.AttachThreadInput(me, other, True)
            try:
                self.u.BringWindowToTop(hwnd)
                self.u.SetForegroundWindow(hwnd)
                self.u.SetFocus(hwnd)
            finally:
                self.u.AttachThreadInput(me, other, False)
            self.root.focus_force()
        except Exception:
            pass

    def root_hwnd(self):
        """The real top-level (framed) window handle.

        Tk's winfo_id() gives the CHILD client area, while GetForegroundWindow()
        returns the framed top-level parent - so comparing winfo_id() to the
        foreground window can never be true. Walk up with GetAncestor(GA_ROOT)."""
        return self.u.GetAncestor(self.root.winfo_id(), self.GA_ROOT)

    def _focused(self):
        """Am I the foreground window?

        Primary test is the process id: this process has exactly one window, so
        "the foreground window belongs to my process" is unambiguous and needs no
        handle gymnastics. The GA_ROOT comparison is kept as a second opinion."""
        fg = self._fg()
        return (self._fg_pid() == self.pid) or (fg == self.root_hwnd())

    def _tick(self):
        u = self.u
        live = self._focused()
        self.foc.config(text='键盘控制已启用' if live
                             else '请点击此窗口启用键盘控制',
                        fg='#7fe0a0' if live else '#ff8080')
        self.frame.config(bg='#3aa060' if live else '#4a3030')
        # expose the raw numbers, so a future "it says not focused" report can be
        # settled from the window itself instead of a separate probe script
        self.dbg.config(text='fgPID=%d myPID=%d  winfo=0x%x root=0x%x fg=0x%x'
                             % (self._fg_pid(), self.pid, self.root.winfo_id(),
                                self.root_hwnd(), self._fg()))

        mask = 0
        names = []
        if live:
            # Show the KEY that is down and an arrow for the direction it drives, so
            # the readout cannot be mistaken for "my key became another key".
            for (vks, bit), label in zip(self.masks, self.mask_labels):
                if any(u.GetAsyncKeyState(vk) & 0x8000 for vk in vks):
                    mask |= bit
                    names.append(label)
            for vk, byte in self.taps:
                down = bool(u.GetAsyncKeyState(vk) & 0x8000)
                if down and not self.last_down.get(vk):
                    self.link.send(byte)
                    self.sent += 1
                self.last_down[vk] = down
        else:
            for vk, _ in self.taps:
                self.last_down[vk] = False

        now = time.monotonic()
        if mask != self.last_mask or now - self.last_state_send >= 0.1:
            self.link.send(b'*' + bytes([mask]))
            self.last_mask = mask
            self.last_state_send = now
        self.dir.config(text='正在按下：' + ('   '.join(names) if names else '无') +
                             '     已发送 %d 次按键' % self.sent)

        line = self.link.pop_line()
        if line:
            self.status = line[-120:]
        self.log.config(text=self.status)
        self.root.after(16, self._tick)

    def quit(self):
        try:
            self.link.send(b'*' + bytes([0]))     # release held directions
            time.sleep(0.05)
        except Exception:
            pass
        self.root.after(80, self.root.destroy)

    def run(self):
        self.root.mainloop()


def main():
    if args.load:
        jtag_load()
    try:
        link = Link(args.port, args.baud)
    except serial.SerialException as e:
        raise SystemExit('无法打开串口 %s：%s。请关闭其他占用串口的程序。' % (args.port, e))
    print('已连接 %s，波特率 %d。请在控制窗口内操作。' %
          (args.port, args.baud))
    win = Window(link)
    try:
        win.run()
    finally:
        link.close()
    print('控制窗口已关闭。')


if __name__ == '__main__':
    main()
