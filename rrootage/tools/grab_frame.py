# -*- coding: utf-8 -*-
"""从板子抓一张原始帧缓冲（不压缩不缩放）：发 'P' -> 收 "SHOTRAW1"+12B头+640*480*4 字节。
用法: python tools/grab_frame.py <启动后等待秒数> <输出前缀> [是否发回车开局]
"""
import sys
import time

import serial

wait = float(sys.argv[1]) if len(sys.argv) > 1 else 8.0
prefix = sys.argv[2] if len(sys.argv) > 2 else 'board/tmp/frame'
start = (sys.argv[3] == '1') if len(sys.argv) > 3 else False
W, H = 640, 480
NEED = W * H * 4

port = 'COM11'


def rd():
    return serial.Serial(port, 115200, timeout=0.5)


s = rd()
# 重新同步到"启动完成"：读掉一段启动日志
t0 = time.time()
boot = b''
while time.time() - t0 < wait:
    try:
        d = s.read(8192)
    except Exception:
        try:
            s.close()
        except Exception:
            pass
        time.sleep(0.5)
        try:
            s = rd()
        except Exception:
            time.sleep(1)
        continue
    if d:
        boot += d
print('boot log %d bytes (含 title/start 标记: %s)' % (len(boot), b'start' in boot or b'[rr] st' in boot))

if start:
    try:
        s.write(b'\r\r')
        print('sent CR (start game)')
    except Exception as e:
        print('write err', e)
    t1 = time.time()
    while time.time() - t1 < 6.0:          # 让画面热起来（boss 开始攻击）
        try:
            s.read(8192)
        except Exception:
            pass

try:
    s.write(b'p')
    print('sent P (screenshot)')
except Exception as e:
    print('write err', e)

buf = bytearray()
t0 = time.time()
done = False
while time.time() - t0 < 400:
    try:
        d = s.read(65536)
    except Exception:
        try:
            s.close()
        except Exception:
            pass
        time.sleep(0.5)
        try:
            s = rd()
        except Exception:
            time.sleep(1)
        continue
    if d:
        buf += d
    i = buf.find(b'SHOTRAW1')
    if i >= 0 and len(buf) >= i + 8 + 12 + NEED:
        body = bytes(buf[i + 8 + 12: i + 8 + 12 + NEED])
        tail = bytes(buf[i + 8 + 12 + NEED: i + 8 + 12 + NEED + 16])
        if b'SHOTEND1' in tail or len(buf) >= i + 8 + 12 + NEED:
            import struct
            w, h, magic = struct.unpack('<III', bytes(buf[i + 8:i + 20]))
            print('header: %dx%d magic %08x  收到 %d 字节  用时 %.1f s' % (w, h, magic, len(body), time.time() - t0))
            open(prefix + '.raw', 'wb').write(body)
            print('saved', prefix + '.raw', len(body))
            done = True
            break
    if b'SHOTEND1' in buf:
        print('SHOTEND 但数据不足: %d' % len(buf))
        break
if not done:
    print('FAILED: got %d bytes (SHOTRAW1 %s)' % (len(buf), b'SHOTRAW1' in buf))
try:
    s.close()
except Exception:
    pass
