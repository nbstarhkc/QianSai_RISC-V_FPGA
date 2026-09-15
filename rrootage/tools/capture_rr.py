#!/usr/bin/env python3
"""capture_rr.py — run the ORIGINAL rRootage (rr.exe, shipped with the repo) and
grab real frames from its window. This is the ground truth for art comparison.

The window is OpenGL, so GDI BitBlt/PrintWindow usually returns black; instead
the window is brought to the foreground and the screen region is grabbed.
Usage: python capture_rr.py <rrootage_dir> <out_dir> [n_frames]
"""
import ctypes, ctypes.wintypes as wt
import subprocess, sys, time, os
from PIL import ImageGrab

u32 = ctypes.windll.user32

def find_window(substr):
    found = []
    def cb(hwnd, _):
        n = u32.GetWindowTextLengthW(hwnd)
        if n:
            buf = ctypes.create_unicode_buffer(n+1)
            u32.GetWindowTextW(hwnd, buf, n+1)
            if substr.lower() in buf.value.lower():
                found.append((hwnd, buf.value))
        return True
    CB = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
    u32.EnumWindows(CB(cb), 0)
    return found

def rect_of(hwnd):
    """client area only (excludes the title bar / borders)"""
    r = wt.RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    pt = wt.POINT(0, 0)
    u32.ClientToScreen(hwnd, ctypes.byref(pt))
    return (pt.x, pt.y, pt.x + r.right, pt.y + r.bottom)

def focus(hwnd):
    u32.ShowWindow(hwnd, 9)          # SW_RESTORE
    u32.SetForegroundWindow(hwnd)
    time.sleep(0.6)

def send_key(vk):
    u32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.06)
    u32.keybd_event(vk, 0, 2, 0)
    time.sleep(0.25)

def main():
    rr_dir, out_dir = sys.argv[1], sys.argv[2]
    n = int(sys.argv[3]) if len(sys.argv) > 3 else 3
    os.makedirs(out_dir, exist_ok=True)
    proc = subprocess.Popen([os.path.join(rr_dir, 'rr.exe')], cwd=rr_dir)
    print('rr.exe pid', proc.pid)
    time.sleep(3.0)

    wins = find_window('rootage') or find_window('SDL')
    if not wins:
        print('window not found; capturing the whole screen instead')
        hwnd = None
    else:
        hwnd, title = wins[0]
        print('window:', hex(hwnd), repr(title))
    shots = []
    for i in range(n):
        if hwnd:
            focus(hwnd)
            bbox = rect_of(hwnd)
        else:
            bbox = None
        img = ImageGrab.grab(bbox=bbox, all_screens=True) if bbox else ImageGrab.grab(all_screens=True)
        p = os.path.join(out_dir, 'orig_%d.png' % (i+1))
        img.save(p)
        shots.append(p)
        print('saved', p, img.size)
        # try to advance the title menu into a real game
        if i == 0:
            for _ in range(2):
                send_key(0x0D)   # Enter
        elif i == 1:
            send_key(0x20)       # Space
    time.sleep(0.8)
    proc.terminate()
    try: proc.wait(timeout=5)
    except Exception: subprocess.run(['taskkill', '/F', '/PID', str(proc.pid)],
                                     capture_output=True)
    print('done; frames:', shots)

main()
