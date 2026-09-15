#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""rr_keyboard.py —— 用电脑键盘控制板上的 rRootage（通过串口把按键转发给板子）。

为什么需要：板上只有 4 个按键，标题里要选关/选模式、游戏里要移动，按起来很别扭。
这个脚本让你用电脑键盘玩：方向键/WASD 移动，回车开始，m 切模式，p 抓帧，k 打爆 boss。

用法：直接双击桌面上的「rRootage键盘控制.bat」。
      或命令行：python tools/rr_keyboard.py [--port COM11] [--selftest]

按键对照（板端 UART 协议，见 sim/frame_sim.c 的 UART 分支）：
    方向键 / WASD      上 w   下 s   左 a   右 d
    回车 / 小键盘回车   开始（标题页确认 / 选关格确认）
    空格               切换射击（激光开/关）
    M                  标题页循环切模式
    P                  截图（板子会把 640x480x4 原始帧从串口吐出来，约 107 秒）
    K                  立刻打爆 boss（性能压测用）
    ESC / Q            退出脚本

注意：
- 键盘只在**控制台窗口是前台窗口**时生效（避免你在别的窗口打字时误操作板子）。
- 按住方向键会以 40ms 间隔持续发送；松手立刻发一个 "." 让板端马上停（板端自身的
  自动松开是 ~160ms，发 "." 更跟手）。
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import sys
import threading
import time

try:
    import serial
except ImportError:
    sys.stderr.write("需要 pyserial：pip install pyserial\n")
    raise SystemExit(1)

# ---------------- 控制台编码（Windows 控制台默认 GBK，中文帮助会乱码） ----------------
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

u32 = ctypes.windll.user32

VK_LBUTTON_DUMMY = 0
# 方向 -> 该方向的所有按键（任一按下即算按住）
#   a=左 d=右 w=上 s=下（板端 UART 协议）
DIR_KEYS = {
    "a": (0x25, 0x41),   # ← / A
    "d": (0x27, 0x44),   # → / D
    "w": (0x26, 0x57),   # ↑ / W
    "s": (0x28, 0x53),   # ↓ / S
}
DIRS = tuple(DIR_KEYS)
ONESHOT = {
    0x0D: b"\r",                   # 回车
    0x20: b" ",                    # 空格（切射击）
    0x4D: b"m",                    # M 切模式
    0x50: b"p",                    # P 截图
    0x4B: b"k",                    # K 打爆 boss
}
QUIT = {0x1B, 0x51}                # ESC / Q

BANNER = """
=== rRootage 键盘控制 ===
  方向键 / WASD   移动
  回车            开始（标题页）/ 确认
  空格            切换射击（激光开/关）
  M               切模式      P 截图      K 打爆 boss
  ESC 或 Q        退出
* 默认**始终发送**按键（不要求窗口在前台）—— 按 F12 可以随时暂停/继续。
  想恢复"只在窗口前台时发键"（防误操作），用 --focus-only 启动。
* 前提：板子上正在跑游戏（屏幕上能看到标题页/游戏画面）。如果刚烧过 Flash，
  板子会停在 flash-loader —— 断电重上电，或让我重新 deploy 一次。
  标题页里：左右键选关，M 切模式，回车开始（金色大格子是弹幕最密的演示关）。
"""


def candidate_ports(explicit=None):
    """候选串口列表。

    只取 **USB 串口**：机器上通常还有"蓝牙链接上的标准串行"这类口，打开它们会阻塞很久
    （实测脚本会卡在那里，表现成"按了没反应"）。COM11 优先（板子的 UART 一直在它上面）。
    """
    if explicit:
        return [explicit]
    usb = []
    try:
        import serial.tools.list_ports as lp
        for p in lp.comports():
            d = (p.description or "").upper()
            if "USB" in d or "FTDI" in d:
                usb.append(p.device)
    except Exception:
        pass
    if not usb:
        return ["COM11", "COM12", "COM5"]
    usb.sort(key=lambda x: (x != "COM11", x))
    return usb[:3]


def probe_port(port, secs=0.8):
    """能打开就返回 True；顺带看看有没有板端日志（有的话优先选它）。"""
    try:
        with serial.Serial(port, 115200, timeout=0.2) as s:
            s.reset_input_buffer()
            t0 = time.time()
            buf = b""
            while time.time() - t0 < secs:
                buf += s.read(4096)
                if b"[rr]" in buf or b"BOOT:" in buf or b"BLT2" in buf:
                    return True, True
            return True, False
    except Exception:
        return False, False


def find_port(explicit=None):
    """找板子的串口，打印探测过程（绝不静默）。"""
    cands = candidate_ports(explicit)
    if explicit:
        return explicit
    first_open = None
    for p in cands:
        ok, has_log = probe_port(p)
        if not ok:
            print("  串口 %-6s 打不开（可能被别的程序占用）" % p)
            continue
        if has_log:
            return p
        print("  串口 %-6s 能打开但没有板端日志" % p)
        if first_open is None:
            first_open = p
    if first_open:
        return first_open
    print("  !! 一个 USB 串口都打不开，退回 COM11（可用 --port 指定）")
    return "COM11"


class Board:
    """串口收发。读取放在独立线程里 —— 板端日志是间歇到达的，靠主循环每 2 秒轮询一次
    会经常整个窗口拿不到完整行，从而误报“板子没日志”。"""

    def __init__(self, port):
        self.port = port
        self.s = None
        self.lock = threading.Lock()
        self.lines = []                 # 最近解析出的 tick 行（只留最后一条）
        self.buf = b""
        self.last_data = 0.0            # 最后一次收到字节的时间
        self.rx_bytes = 0
        self.open()

    def open(self):
        try:
            s = serial.Serial(self.port, 115200, timeout=0.2)
            self.s = s
            self.last_data = time.time()
            t = threading.Thread(target=self._reader, args=(s,), daemon=True)
            t.start()
            return True
        except Exception as e:
            self.s = None
            print("串口打开失败 %s: %s" % (self.port, e))
            return False

    def _reader(self, s):
        buf = b""
        while self.s is s:
            try:
                d = s.read(4096)
            except Exception:
                d = None
            if d is None:
                break
            if not d:
                continue
            self.rx_bytes += len(d)
            self.last_data = time.time()
            buf += d
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                ln = raw.decode("ascii", "replace").replace("\r", "")
                if "tick " in ln and " st " in ln:
                    with self.lock:
                        self.lines.append(ln)
                        if len(self.lines) > 8:
                            self.lines = self.lines[-4:]
        try:
            s.close()
        except Exception:
            pass

    def send(self, data):
        if self.s is None:
            if not self.open():
                return
        try:
            self.s.write(data)
        except Exception:
            try:
                self.s.close()
            except Exception:
                pass
            self.s = None

    def poll_log(self):
        """返回缓冲区里最后一行 tick（没有就返回 None）。"""
        with self.lock:
            return self.lines[-1] if self.lines else None

    def silent_seconds(self):
        return time.time() - self.last_data


def foreground_is_console():
    """控制台窗口是前台窗口才发键（防误操作）。

    注意：如果进程根本没有控制台（比如用 pythonw.exe 启动、或输出被重定向），
    GetConsoleWindow() 返回 0 —— 这时不能一律判为“不在前台”，否则会静默不响应，
    很难排查。这种情况退化为“总是允许”。"""
    try:
        hc = ctypes.windll.kernel32.GetConsoleWindow()
        if not hc:
            return True
        # Windows 11 的默认终端是 Windows Terminal：GetConsoleWindow() 给的是一个
        # 不可见的伪窗口，焦点判断无从谈起 —— 这时退化为“总是允许”，否则会静默不响应。
        if not u32.IsWindowVisible(hc):
            return True
        return u32.GetForegroundWindow() == hc
    except Exception:
        return True


def down(vk):
    return (u32.GetAsyncKeyState(vk) & 0x8000) != 0


FOCUS_ONLY = False

def main():
    global IGNORE_FOCUS
    ap = argparse.ArgumentParser(description="用电脑键盘控制板上的 rRootage")
    ap.add_argument("--port", default=None, help="串口名，默认自动探测（通常 COM11）")
    ap.add_argument("--selftest", action="store_true", help="只发一次回车就退出（自检用）")
    ap.add_argument("--focus-only", action="store_true",
                    help="只在控制台窗口是前台窗口时才发键（默认始终发送）")
    ap.add_argument("--ignore-focus", action="store_true",
                    help="（已废弃，忽略；默认就是始终发送）")
    a = ap.parse_args()
    global FOCUS_ONLY
    # 默认始终发送：Windows 11 默认终端是 Windows Terminal，GetConsoleWindow() 拿到的是
    # 假句柄，用焦点判断会永远"不在前台"→ 一个键都发不出去（实测踩过）。
    FOCUS_ONLY = bool(a.focus_only) or (os.environ.get("RR_KBD_FOCUS_ONLY") == "1")

    print(BANNER)
    if not a.port:
        print("正在找串口...")
    port = find_port(a.port)
    b = Board(port)
    print("串口: %s" % port)

    if a.selftest:
        b.send(b"\r")
        time.sleep(0.3)
        print("selftest: 已发送回车 (\\r)")
        return 0

    print("就绪。直接按键即可（不需要窗口在前台）；F12 暂停/继续发送。\n")

    held = {k: 0.0 for k in DIRS}      # 方向键：上次发送时间
    released = {k: True for k in DIRS}  # 方向键：是否已发过“松手”
    prev = {}                          # 单发键：上次按下状态
    last_status = 0.0
    silent = 0
    paused = False
    was_focused = True
    warned_silent = False
    try:
        while True:
            now = time.time()
            if FOCUS_ONLY:
                focused = foreground_is_console()
            else:
                focused = True
            # F12 暂停/继续（不依赖焦点判断，自己掌握）
            f12 = down(0x7B)
            if f12 and not prev.get(0x7B):
                paused = not paused
                print("")
                print("  == %s ==" % ("已暂停发送（再按 F12 继续）" if paused else "继续发送按键"))
                print("")
            prev[0x7B] = f12
            if paused:
                focused = False

            for ch, vks in DIR_KEYS.items():
                pressed = focused and any(down(vk) for vk in vks)
                if pressed:
                    if now - held[ch] > 0.040:       # 40ms 重发 → 板端连续移动
                        b.send(ch.encode())
                        held[ch] = now
                    released[ch] = False
                elif not released[ch]:
                    b.send(b".")                      # 松手：立刻停（板端自身要 ~160ms）
                    released[ch] = True

            for vk, data in ONESHOT.items():
                d = focused and down(vk)
                if d and not prev.get(vk):
                    b.send(data)
                    print("  -> %s" % data.decode("ascii", "replace").replace("\r", "回车").strip())
                prev[vk] = d

            for vk in QUIT:
                if focused and down(vk):
                    print("退出。")
                    return 0

            if now - last_status > 2.0:
                last_status = now
                ln = b.poll_log()
                if ln:
                    print("  板端: %s" % ln[:110])
                    warned_silent = False
                if b.silent_seconds() > 5.0 and not warned_silent:
                    warned_silent = True
                    print("")
                    print("  !! 板子一直没有日志输出。可能原因：")
                    print("     1) 刚跑过 flash_tool.py read/write（那会把 flash-loader 打进 FPGA，游戏停了）")
                    print("        解决：重新部署 -> python tools/deploy_app.py firmware/build/game.bin --bit board/outflow/riscv_hdmi.bit")
                    print("        或者干脆断电重上电（Flash 里已固化最新版）")
                    print("     2) 串口不对（当前 %s）—— 用 --port COMxx 指定" % b.port)
                    print("     3) 板子没上电 / USB 没插")
                    print("")
                if not focused and was_focused:
                    print("  (已暂停发送 —— 按 F12 继续；或去掉 --focus-only)")
            else:
                b.poll_log()
            was_focused = focused

            time.sleep(0.010)
    except KeyboardInterrupt:
        print("\n退出。")
    finally:
        try:
            if b.s:
                b.s.close()
        except Exception:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
