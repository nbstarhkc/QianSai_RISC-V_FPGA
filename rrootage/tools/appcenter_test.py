#!/usr/bin/env python3
"""应用中心上板验证：JTAG 灌一个镜像 -> 抓完整启动链 -> 按时刻发按键。

和 tools/deploy_app.py 的区别：它不发 APP1 包（loader 现在自己从 Flash 启动），
只负责"灌位流 + 听串口 + 按键"，用来验证：
    BOOT 横幅(hw/boot_ctr) -> loader 装 app -> 应用中心菜单 -> 选择动作

用法：
  python tools/appcenter_test.py --img tmp/bootcenter/imageA.hex --secs 14
  python tools/appcenter_test.py --img tmp/bootcenter/imageA.hex --secs 16 "4:\\r"
  （时间:按键，按键写法同 board_console.py：\\r=回车、s/d=上下、任意字符）
"""
import argparse
import re
import subprocess
import sys
import threading
import time

import serial

PGM = r"D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat"
PROFILE = "Generic Board Profile Using FT4232H"


def jtag_program(path):
    lst = subprocess.run(["cmd", "/d", "/c", PGM, "--list_usb"], capture_output=True,
                         text=True, errors="replace", timeout=120).stdout
    urls = re.findall(r"url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)", lst)
    if len(urls) != 1:
        print(lst)
        raise SystemExit("expected exactly one FT4232H channel B url, got %r" % urls)
    r = subprocess.run(["cmd", "/d", "/c", PGM, path, "-m", "jtag", "--url", urls[0],
                        "--board_profile", PROFILE, "--jtag_clock_freq", "6000000"],
                       capture_output=True, text=True, errors="replace", timeout=300)
    out = r.stdout + r.stderr
    ok = "finished with JTAG programming" in out
    print("JTAG 灌 %s: %s" % (path, "PASS" if ok else "FAIL"))
    if not ok:
        print("\n".join(out.splitlines()[-10:]))
    return ok


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--img', required=True, help='JTAG 要灌的位流（.bit 或 Efinity .hex）')
    ap.add_argument('--port', default='COM11')
    ap.add_argument('--secs', type=float, default=14.0)
    ap.add_argument('--no-program', action='store_true')
    ap.add_argument('keys', nargs='*', help='时间:按键，例如 4:\\r 或 6:s')
    a = ap.parse_args()

    log = []
    stop = False

    try:
        ser = serial.Serial(a.port, 115200, timeout=0.05)
    except Exception as e:
        raise SystemExit('!! 打不开 %s: %s（键盘脚本是不是在跑？）' % (a.port, e))

    def reader():
        while not stop:
            try:
                d = ser.read(4096)
                if d:
                    log.append(d)
                    sys.stdout.write(d.decode('utf-8', 'replace'))
                    sys.stdout.flush()
            except Exception:
                time.sleep(0.01)

    th = threading.Thread(target=reader, daemon=True)
    th.start()

    if not a.no_program:
        if not jtag_program(a.img):
            stop = True; ser.close()
            raise SystemExit(1)

    t0 = time.time()
    plan = []
    for k in a.keys:
        t, _, s = k.partition(':')
        plan.append((float(t), s.encode().decode('unicode_escape').encode('latin1')))
    plan.sort()
    sent = 0
    while time.time() - t0 < a.secs:
        el = time.time() - t0
        while sent < len(plan) and el >= plan[sent][0]:
            print('\n>>> [%5.1fs] 发按键 %r' % (el, plan[sent][1]))
            try: ser.write(plan[sent][1])
            except Exception as e: print('   写入失败', e)
            sent += 1
        time.sleep(0.02)
    stop = True
    time.sleep(0.2)
    ser.close()

    text = b''.join(log).decode('utf-8', 'replace')
    print('\n\n========== 小结 ==========')
    for pat in ('BOOT: hw', 'BOOT: image', 'BOOT: running', 'BOOT: app returned',
                '[menu]', '[rr]', 'hw ', 'SMOKE', 'ERR', 'ERROR'):
        hits = [l for l in text.splitlines() if pat in l]
        if hits:
            print('%-14s x%-3d  最后: %s' % (pat, len(hits), hits[-1][:110]))


if __name__ == '__main__':
    main()
