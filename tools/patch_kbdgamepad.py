#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""给 tools/rr_keyboard.py 加手柄支持（Windows XInput，零依赖）。

手柄插在电脑上（2.4G 接收器 / Type-C 线都行，只要 Windows 认成 Xbox 手柄），
脚本把按键/摇杆转成板端认的 UART 键字节——和键盘是同一套协议，所以：
  · 不需要改 FPGA / 不需要改游戏；
  · 手柄和键盘可以同时用（谁按都算）。

映射（和键盘一致）：
  十字键 / 左摇杆(死区)   上下左右
  A / Start              回车（标题=开始、游戏内=确认）
  B                      m（切模式）
  X                      p（抓帧）
  Y                      空格（切换射击/激光）
  LT / RT                按住时持续发 q（原版"按住射击=慢速移动"）
  Back                   发 .（立刻松开所有方向）
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
P = os.path.join(ROOT, 'tools', 'rr_keyboard.py')

GP_CLASS = '''

# ---------------- 手柄（XInput，零依赖） ----------------
class Gamepad:
    """Windows XInput 手柄。插上就能用，不需要 pygame；没插就是 available()=False。"""
    XINPUT_DLLS = ("xinput1_4", "xinput1_3", "xinput9_1_0")
    # 按钮位（XInput）
    DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT = 0x0001, 0x0002, 0x0004, 0x0008
    START, BACK = 0x0010, 0x0020
    LB, RB = 0x0100, 0x0200
    A, B, X, Y = 0x1000, 0x2000, 0x4000, 0x8000
    DEAD = 9000        # 左摇杆死区

    def __init__(self):
        self.dll = None
        self.idx = None
        for name in self.XINPUT_DLLS:
            try:
                self.dll = ctypes.windll.LoadLibrary(name)
                break
            except Exception:
                self.dll = None
        self.prev_buttons = 0
        self.prev_extra = 0

    def _read(self, idx):
        class PAD(ctypes.Structure):
            _fields_ = [("buttons", ctypes.c_ushort), ("lt", ctypes.c_ubyte), ("rt", ctypes.c_ubyte),
                        ("lx", ctypes.c_short), ("ly", ctypes.c_short),
                        ("rx", ctypes.c_short), ("ry", ctypes.c_short)]
        class ST(ctypes.Structure):
            _fields_ = [("packet", ctypes.c_ulong), ("pad", PAD)]
        st = ST()
        if self.dll.XInputGetState(idx, ctypes.byref(st)) != 0:
            return None
        return st.pad

    def poll(self):
        """返回 (dirs:set, oneshots:list[bytes], fire:bool)；没插返回 None。"""
        if self.dll is None:
            return None
        if self.idx is None:                     # 每轮找一次，支持热插拔
            for i in range(4):
                if self._read(i) is not None:
                    self.idx = i
                    print("  手柄已识别：XInput #%d" % i)
                    break
            if self.idx is None:
                return None
        pad = self._read(self.idx)
        if pad is None:
            self.idx = None
            return None
        d = set()
        b = pad.buttons
        if b & self.DPAD_UP or pad.ly > self.DEAD:
            d.add("w")
        if b & self.DPAD_DOWN or pad.ly < -self.DEAD:
            d.add("s")
        if b & self.DPAD_LEFT or pad.lx < -self.DEAD:
            d.add("a")
        if b & self.DPAD_RIGHT or pad.lx > self.DEAD:
            d.add("d")
        new = b & ~self.prev_buttons
        out = []
        if new & (self.A | self.START):
            out.append(b"\\r")
        if new & self.B:
            out.append(b"m")
        if new & self.X:
            out.append(b"p")
        if new & self.Y:
            out.append(b" ")
        if new & self.BACK:
            out.append(b".")
        self.prev_buttons = b
        fire = bool(pad.lt > 100 or pad.rt > 100)
        return (d, out, fire)
'''

OLD_DIRS = '''            for ch, vks in DIR_KEYS.items():
                pressed = focused and any(down(vk) for vk in vks)
                if pressed:'''
NEW_DIRS = '''            gp = gamepad.poll() if gamepad else None
            gp_dirs = gp[0] if gp else set()
            for ch, vks in DIR_KEYS.items():
                pressed = focused and (any(down(vk) for vk in vks) or ch in gp_dirs)
                if pressed:'''

OLD_SHOT = '''            for vk, data in ONESHOT.items():
                d = focused and down(vk)
                if d and not prev.get(vk):
                    b.send(data)
                    print("  -> %s" % data.decode("ascii", "replace").replace("\\r", "回车").strip())
                prev[vk] = d'''
NEW_SHOT = '''            for vk, data in ONESHOT.items():
                d = focused and down(vk)
                if d and not prev.get(vk):
                    b.send(data)
                    print("  -> %s" % data.decode("ascii", "replace").replace("\\r", "回车").strip())
                prev[vk] = d

            if gp:                               # 手柄的单发键与扳机
                for data in gp[1]:
                    b.send(data)
                    print("  -> 手柄 %s" % data.decode("ascii", "replace").replace("\\r", "回车").strip())
                if gp[2] and not gp_fire:
                    if now - held["__fire__"] > 0.040:      # 按住时持续发 q（= 原版按住射击）
                        b.send(b"q")
                        held["__fire__"] = now
                gp_fire = gp[2]'''

OLD_INIT = '''    print("就绪。直接按键即可（不需要窗口在前台）；F12 暂停/继续发送。\\n")

    held = {k: 0.0 for k in DIRS}      # 方向键：上次发送时间'''
NEW_INIT = '''    global gamepad
    gamepad = Gamepad()
    if gamepad.dll is None:
        print("（没找到 XInput，手柄不可用；键盘照常）")
    else:
        print("手柄：插上就能用（十字键/左摇杆=方向，A=开始，B=切模式，X=抓帧，Y=切射击，扳机=按住射击）")
    print("就绪。按键即可（不需要窗口在前台）；F12 暂停/继续发送。\\n")

    held = {k: 0.0 for k in DIRS}      # 方向键：上次发送时间
    held["__fire__"] = 0.0
    gp_fire = False'''


def main():
    raw = open(P, 'rb').read()
    crlf = b'\r\n' in raw
    t = raw.decode('utf-8').replace('\r\n', '\n')
    if 'class Gamepad' in t:
        print('已经加过了，跳过')
        return
    # 1) 插入 Gamepad 类（放在 def main 之前）
    anchor = '\ndef main():'
    assert t.count(anchor) == 1
    t = t.replace(anchor, GP_CLASS + '\n' + anchor)
    # 2) 主循环三处
    for old, new in ((OLD_DIRS, NEW_DIRS), (OLD_SHOT, NEW_SHOT), (OLD_INIT, NEW_INIT)):
        assert t.count(old) == 1, old[:60]
        t = t.replace(old, new)
    # 3) 全局变量
    t = t.replace('def main():\n    global IGNORE_FOCUS',
                  'gamepad = None\n\n\ndef main():\n    global IGNORE_FOCUS')
    open(P, 'wb').write(t.replace('\n', '\r\n').encode('utf-8') if crlf else t.encode('utf-8'))
    print('patched', P)


if __name__ == '__main__':
    main()
