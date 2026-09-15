# -*- coding: utf-8 -*-
"""把键盘脚本的串口读取改成独立线程（更稳），并按“最后一次收到数据的时间”判静默。

原来 poll_log 是“每 2 秒轮询读一次、顺便解析”，板子日志是间歇到达的，于是经常
整窗拿不到完整行 → 误报“板子一直没日志”。改成：
- 后台线程持续读（0.2s 超时）→ 追加到缓冲区 + 记录 last_data 时间
- 主循环只从缓冲区里取最后一行 tick
- 静默判定 = 超过 5 秒没收到任何字节（而不是“某个 2 秒窗口没解析出 tick”）
"""
import io

P = 'tools/rr_keyboard.py'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep('''import os
import sys
import time''', '''import os
import sys
import threading
import time''', 'import threading')

OLD_CLASS = '''class Board:
    def __init__(self, port):
        self.port = port
        self.s = None
        self.buf = b""
        self.open()

    def open(self):
        try:
            self.s = serial.Serial(self.port, 115200, timeout=0)
            return True
        except Exception as e:
            self.s = None
            print("串口打开失败 %s: %s" % (self.port, e))
            return False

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

    def poll_log(self, max_s=1.0):
        """读一点板端日志，返回最后一行 [rr] tick（用来在窗口里显示当前状态）。"""
        if self.s is None:
            return None
        out = None
        try:
            d = self.s.read(8192)
        except Exception:
            try:
                self.s.close()
            except Exception:
                pass
            self.s = None
            return None
        if not d:
            return None
        self.buf += d
        while b"\\n" in self.buf:
            raw, self.buf = self.buf.split(b"\\n", 1)
            ln = raw.decode("ascii", "replace").replace("\\r", "")
            if "tick " in ln and " st " in ln:
                out = ln
        if len(self.buf) > 65536:
            self.buf = self.buf[-4096:]
        return out'''

NEW_CLASS = '''class Board:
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
            while b"\\n" in buf:
                raw, buf = buf.split(b"\\n", 1)
                ln = raw.decode("ascii", "replace").replace("\\r", "")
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
        return time.time() - self.last_data'''

rep(OLD_CLASS, NEW_CLASS, 'Board 改成读取线程')

# 主循环：不再依赖 poll_log 是否有数据来判静默
rep('''                if ln:
                    print("  板端: %s" % ln[:110])
                    silent = 0
                    warned_silent = False
                else:
                    silent += 1
                    if silent == 3 and not warned_silent:
                        warned_silent = True''',
    '''                if ln:
                    print("  板端: %s" % ln[:110])
                    warned_silent = False
                if b.silent_seconds() > 5.0 and not warned_silent:
                    warned_silent = True''', '静默判定改为无数据超时')

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
