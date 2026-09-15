# -*- coding: utf-8 -*-
"""板端串口控制台：读日志 + 在指定时刻按键（板子已经在跑 app，不会再复位）。

用法:
  python tools/board_console.py <seconds> [ "<秒>:<按键>" ... ] [--grep PAT] [--port COM11]

按键写法:  \r=回车(标题里=开始)  p=截图  m=切模式  空格  以及任意字面字符
例:
  python tools/board_console.py 30 "3:\\r"                # 第 3 秒发回车开局，共听 30 秒
  python tools/board_console.py 20 "2:\\r" "8:m" --grep rr # 开局后第 8 秒切模式

结束时打印小结：engine error / INVALID / uf 计数 + 最后一行 tick。
"""
import re
import sys
import time

import serial

PORT = "COM11"
argv = sys.argv[1:]
grep = None
if "--grep" in argv:
    i = argv.index("--grep")
    grep = argv[i + 1].lower()
    del argv[i:i + 2]
if "--port" in argv:
    i = argv.index("--port")
    PORT = argv[i + 1]
    del argv[i:i + 2]
secs = float(argv[0]) if argv else 20.0
sched = []
for a in argv[1:]:
    t, _, k = a.partition(":")
    sched.append((float(t), k.encode().decode("unicode_escape").encode("latin-1")))
sched.sort()


def rd():
    return serial.Serial(PORT, 115200, timeout=0.3)


s = rd()
t0 = time.time()
buf = b""
lines = []
sent = 0
while time.time() - t0 < secs:
    el = time.time() - t0
    while sent < len(sched) and el >= sched[sent][0]:
        try:
            s.write(sched[sent][1])
            print("[%6.2f] >>> 发送 %r" % (el, sched[sent][1]))
        except Exception as e:
            print("[%6.2f] write err %s" % (el, e))
        sent += 1
    try:
        d = s.read(65536)
    except Exception:
        try:
            s.close()
        except Exception:
            pass
        time.sleep(0.4)
        try:
            s = rd()
        except Exception:
            time.sleep(1)
        continue
    if not d:
        continue
    buf += d
    while b"\n" in buf:
        raw, buf = buf.split(b"\n", 1)
        ln = raw.decode("ascii", "replace").replace("\r", "")
        if not ln.strip():
            continue
        lines.append(ln)
        if grep is None or grep in ln.lower():
            print("[%6.2f] %s" % (el, ln))
try:
    s.close()
except Exception:
    pass

bad = [l for l in lines if re.search(r"error|INVALID|invalid|fail", l, re.I)]
uf = [l for l in lines if re.search(r"\buf[ =]\d", l)]
tick = [l for l in lines if l.startswith("t=") or " st=" in l]
print("---- 小结: %d 行, 可疑(含 error/fail) %d 行, tick 行 %d ----" % (len(lines), len(bad), len(tick)))
for l in bad[:8]:
    print("  ! " + l)
if tick:
    print("  最后 tick: " + tick[-1])
    print("  首   tick: " + tick[0])
