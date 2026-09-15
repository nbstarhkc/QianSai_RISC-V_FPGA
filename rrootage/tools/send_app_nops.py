#!/usr/bin/env python3
"""send_app_nops.py — 把 app 镜像发给板上的 UART bootloader（不依赖 pyserial）。

板上 bootloader 的协议（摘自 riscv_hdmi/firmware/boot.c）：
    'APP1' | u32 length | <length bytes> | u32 byte-sum   -> 载入 0x1000 并跳转
本机没有 pyserial（pip 连不上源），所以直接用 Windows 的 mode + 裸串口文件写：
    cmd /c mode COM11:115200,n,8,1        设波特率
    open(r'\\\\.\\COM11','wb',0)          裸写
分小块发送 + 间隔，避免 FT4232H 通道在大突发时卡住（与他们的 send_app.py 同做法）。

用法：python tools/send_app_nops.py <app.bin> [COM11] [--read SECS]
"""
import argparse
import os
import struct
import subprocess
import sys
import threading
import time


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bin')
    ap.add_argument('port', nargs='?', default='COM11')
    ap.add_argument('--read', type=float, default=3.0, help='发送后监听串口日志的秒数')
    ap.add_argument('--chunk', type=int, default=64)
    ap.add_argument('--gap', type=float, default=0.004)
    args = ap.parse_args()

    data = open(args.bin, 'rb').read()
    frame = (b'APP1' + struct.pack('<I', len(data)) + data
             + struct.pack('<I', sum(data) & 0xFFFFFFFF))
    print('app %d 字节 -> 帧 %d 字节，端口 %s @115200' % (len(data), len(frame), args.port))

    r = subprocess.run(['cmd', '/d', '/c', 'mode', '%s:115200,n,8,1' % args.port],
                       capture_output=True, text=True, errors='replace')
    if r.returncode != 0:
        print('设置波特率失败：', (r.stdout + r.stderr).strip()[:200])
        return 2

    dev = r'\\.\%s' % args.port
    # 先开一个读线程，把 bootloader 的日志抓下来当证据
    log = bytearray()
    stop = threading.Event()

    # 一个 r+b 句柄读写共用（Windows 上一个 COM 端口同时只能被开一次：
    # 先开 'rb' 读线程再开 'wb' 写会 Permission denied）
    f = open(dev, 'r+b', buffering=0)

    def reader():
        while not stop.is_set():
            try:
                b = f.read(1)
                if b:
                    log.extend(b)
            except OSError:
                break

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    time.sleep(0.3)
    t0 = time.time()
    for i in range(0, len(frame), args.chunk):
        f.write(frame[i:i + args.chunk])
        time.sleep(args.gap)
    print('已发送 %.1f KiB，用时 %.2f s' % (len(frame) / 1024.0, time.time() - t0))

    time.sleep(args.read)
    stop.set()
    txt = log.decode('utf-8', 'replace')
    print('--- 串口日志（bootloader 的回执）---')
    print(txt[-800:] if txt else '(无输出)')
    sys.stdout.flush()
    # 读线程可能仍阻塞在 read() 上，直接退出（daemon 线程随之结束），
    # 否则 f.close() 会等挂起的同步读，脚本卡死。
    os._exit(0)


if __name__ == '__main__':
    sys.exit(main())
