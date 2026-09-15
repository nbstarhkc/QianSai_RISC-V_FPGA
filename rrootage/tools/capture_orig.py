# -*- coding: utf-8 -*-
"""跑原版 rr.exe（静音、窗口模式），先抓标题演示（默认 stage 0 / NORMAL），
再按 Z 开局抓对局帧。用于和我们的板端帧做"密度"统计对比。

用法: python tools/capture_orig.py <rrootage_dir> <out_dir> [每段帧数]
输出: <out_dir>/orig_title_1..N.png, <out_dir>/orig_game_1..N.png
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import ImageGrab

u32 = ctypes.windll.user32
VK_Z = 0x5A


def find_window(substr):
    found = []

    def cb(hwnd, _):
        n = u32.GetWindowTextLengthW(hwnd)
        if n:
            buf = ctypes.create_unicode_buffer(n + 1)
            u32.GetWindowTextW(hwnd, buf, n + 1)
            if substr.lower() in buf.value.lower():
                found.append((hwnd, buf.value))
        return True

    CB = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
    u32.EnumWindows(CB(cb), 0)
    return found


def rect_of(hwnd):
    r = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    pt = wt.POINT(0, 0)
    u32.ClientToScreen(hwnd, ctypes.byref(pt))
    return (pt.x, pt.y, pt.x + r.right, pt.y + r.bottom)


def focus(hwnd):
    """SetForegroundWindow 在"调用进程不是前台"时会被 Windows 拒绝：
    先敲一下 ALT 解除前台锁，再置顶（capture_rr.py 就是这么绕过 GDI 黑屏的）。"""
    u32.ShowWindow(hwnd, 9)                    # SW_RESTORE
    u32.keybd_event(0x12, 0, 0, 0)             # ALT down
    u32.SetForegroundWindow(hwnd)
    u32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 3)  # HWND_TOPMOST, SWP_NOMOVE|SWP_NOSIZE
    u32.keybd_event(0x12, 0, 2, 0)             # ALT up
    time.sleep(0.6)


def is_game_frame(img):
    """游戏画面里有大片暗像素（场地背景是深色）；抓到桌面/浏览器时不会有。"""
    px = img.convert('RGB').load()
    w, h = img.size
    dark = 0
    for y in range(0, h, 8):
        for x in range(0, w, 8):
            if max(px[x, y]) < 45:
                dark += 1
    return dark > (w // 8) * (h // 8) // 10


def tap(vk):
    u32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.08)
    u32.keybd_event(vk, 0, 2, 0)


def main():
    rr_dir, out_dir = sys.argv[1], sys.argv[2]
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 6
    os.makedirs(out_dir, exist_ok=True)
    proc = subprocess.Popen([os.path.join(rr_dir, 'rr.exe'), '-nosound'], cwd=rr_dir)
    print('rr.exe pid', proc.pid)
    time.sleep(4.0)
    wins = find_window('rootage') or find_window('SDL')
    if not wins:
        print('找不到窗口'); proc.terminate(); return
    hwnd, title = wins[0]
    print('window:', hex(hwnd), repr(title), rect_of(hwnd))
    focus(hwnd)
    n_ok = 0
    for i in range(n):                      # 标题演示
        im = ImageGrab.grab(bbox=rect_of(hwnd), all_screens=True)
        ok = is_game_frame(im)
        print('title frame %d: %s %s' % (i + 1, im.size, 'game' if ok else 'NOT-GAME(被挡?)'))
        n_ok += ok
        im.save(os.path.join(out_dir, 'orig_title_%d.png' % (i + 1)))
    if n_ok == 0:
        print('!! 抓到的不是游戏画面（窗口被其它窗口挡住？）—— 结果不可用')
    print('title frames saved (%d/%d 像游戏画面)' % (n_ok, n))
    tap(VK_Z)                               # 开局（PAD_BUTTON1 = Z）
    time.sleep(0.5)
    focus(hwnd)
    n_ok = 0
    for i in range(n):                      # 对局
        im = ImageGrab.grab(bbox=rect_of(hwnd), all_screens=True)
        ok = is_game_frame(im)
        print('game frame %d: %s %s' % (i + 1, im.size, 'game' if ok else 'NOT-GAME(被挡?)'))
        n_ok += ok
        im.save(os.path.join(out_dir, 'orig_game_%d.png' % (i + 1)))
    print('game frames saved (%d/%d 像游戏画面)' % (n_ok, n))
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except Exception:
        subprocess.run(['taskkill', '/F', '/PID', str(proc.pid)], capture_output=True)


main()
