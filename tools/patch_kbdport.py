# -*- coding: utf-8 -*-
"""修串口自动探测：不要盲试所有 COM 口（蓝牙串口会阻塞几十秒，脚本卡死、看起来像"没反应"）。

实测：板子 UART 在 COM11，但机器上还有 COM3/4/6/7 是"蓝牙链接上的标准串行"——
打开它们会长时间阻塞。原来的 find_port 会按顺序试所有 COM 口，于是卡在那里，
横幅之后什么都没打印、也一个键发不出去。

改法：
- 候选只取**USB 串口**（描述里含 USB/FTDI），排除蓝牙/内建串口
- COM11 优先（板子的 UART 一直在它上面）
- 最多试 3 个候选；每个最多等 0.8s 找 "[rr]"/"BOOT:" 日志
- 找不到日志也返回“第一个能打开的口”（至少按键能发），并把过程打印出来（不再静默）
"""
import io

P = 'tools/rr_keyboard.py'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'

OLD = '''def find_port(explicit=None):
    """找板子的串口：优先 --port，其次 COM11，再退化为“能收到 [rr] 日志的那个口”。"""
    ports = []
    try:
        import serial.tools.list_ports as lp
        ports = [p.device for p in lp.comports()]
    except Exception:
        ports = ["COM11"]

    cands = []
    if explicit:
        cands = [explicit]
    else:
        for p in ("COM11",):
            if p in ports:
                cands.append(p)
        cands += [p for p in ports if p not in cands and "COM" in p]

    for p in cands:
        try:
            with serial.Serial(p, 115200, timeout=0.4) as s:
                s.reset_input_buffer()
                t0 = time.time()
                buf = b""
                while time.time() - t0 < 1.2:
                    buf += s.read(4096)
                    if b"[rr]" in buf or b"BOOT:" in buf or b"BLT2" in buf:
                        return p
        except Exception:
            continue
    # 都没收到日志也先用第一个候选，至少能发键
    return cands[0] if cands else "COM11"'''

NEW = '''def candidate_ports(explicit=None):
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
    return "COM11"'''

assert OLD.replace('\n', CR) in s, 'find_port'
s = s.replace(OLD.replace('\n', CR), NEW.replace('\n', CR), 1)

# 打印探测过程
old2 = '''    print(BANNER)
    port = find_port(a.port)'''
new2 = '''    print(BANNER)
    if not a.port:
        print("正在找串口...")
    port = find_port(a.port)'''
assert old2.replace('\n', CR) in s, 'banner'
s = s.replace(old2.replace('\n', CR), new2.replace('\n', CR), 1)

io.open(P, 'w', encoding='utf-8', newline='').write(s)
import ast
ast.parse(s)
print('ok: 串口探测只走 USB、打印过程')
