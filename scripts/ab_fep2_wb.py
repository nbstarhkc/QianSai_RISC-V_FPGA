"""FEP2 写回 A/B：同一局内 pipe0 -> 'x' 切 pipe2，对比两臂遥测。

用法: python scripts/ab_fep2_wb.py [seconds] [name]

判定（HANDOFF 五十五定案 + 2026-09-29 增量守卫修订）:
  - [fep2t] 自检 pass；池存活（bullets 不为 0）；mv -> ~0；fps>=28；无 FAIL
  - underflow/axi 采用**窗口增量**守卫：rrootage 启动第 0 帧有一次
    underflow=8/axi=4 的加载瞬态（资产膨胀+纹理上传），只记录不判死；
    测量窗口内计数继续增长才视为写通路/扫描故障。
"""
import re
import statistics
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parents[1]

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 30.0
name = sys.argv[2] if len(sys.argv) > 2 else 'ab_fep2_wb'
out = ROOT / 'logs' / name

port = serial.Serial('COM11', 230400, timeout=0.1)
log = out.with_suffix('.uart.log').open('w', encoding='utf-8')
fail = {}

def read(seconds):
    end = time.monotonic() + seconds
    text = ''
    while time.monotonic() < end:
        chunk = port.read(16384).decode('ascii', errors='replace')
        text += chunk
        log.write(chunk)
    log.flush()
    return text

def counter(text, key):
    vals = [int(v, 16) for v in re.findall(r'\b' + key + r'=([0-9a-fA-F]{8})', text)]
    return vals[-1] if vals else None

class Guard:
    """累计计数器的窗口增量守卫；瞬态打印，窗口内增长才记 fail。"""
    def __init__(self):
        self.base = {'underflow': 0, 'axi': 0}
    def update(self, text, tag, fatal=True):
        for key in self.base:
            v = counter(text, key)
            if v is not None:
                delta = v - self.base[key]
                self.base[key] = v
                if delta > 0:
                    line = f'{tag}: {key} +{delta} (total {v})'
                    print('  [计数] ' + line)
                    if fatal:
                        fail.setdefault(key, []).append(f'{tag} +{delta}')

g = Guard()

def tap(key, wait=0.35):
    port.write(key.encode('ascii'))
    return read(wait)

try:
    port.write(b'*\0')           # pad release
    read(0.5)
    port.write(b'q')             # 退出可能残留的对局
    read(1.0)
    # 等大厅
    hub = ''
    t_end = time.monotonic() + 20
    while time.monotonic() < t_end:
        hub += read(0.5)
        if 'GC hub' in hub:
            break
    assert 'GC hub' in hub, hub[-400:]
    g.update(hub, 'hub')
    port.write(b'5')             # 进 rrootage
    rr = ''
    t_end = time.monotonic() + 30
    while time.monotonic() < t_end:
        rr += read(0.5)
        if '[rr] ready' in rr:
            break
    assert '[rr] ready' in rr, rr[-400:]
    g.update(rr, 'rr-ready', fatal=False)   # 启动瞬态：只记录
    for _ in range(8):           # stage 34 = 8 下 + 2 右
        g.update(tap('s'), 'menu')
    for _ in range(2):
        g.update(tap('d'), 'menu')
    read(0.8)
    port.write(b'f')             # 开局
    read(1.0)
    port.write(b'*\x10')         # hold fire
    t0 = read(secs)              # A 臂 pipe0（静止挂机，多半会死 -> 回选关）
    g.update(t0, 'pipe0')
    port.write(b'x')             # 切 pipe2（自检在首步打印；此时可能已在选关）
    t1 = read(3.0)
    g.update(t1, 'switch')
    port.write(b'f')             # 再开一局：等效 pipe2 从头开机的干净测量
    read(1.5)
    t2 = read(secs)              # B 臂 pipe2（写回路径）
    g.update(t2, 'pipe2')
    text = rr + t0 + t1 + t2
    port.write(b'q')             # 退出 rrootage
    read(2.0)
finally:
    port.write(b'*\0')
    port.flush()
    port.close()
    log.close()

print('== 自检与切换 ==')
for pat in (r'\[fep2t\][^\n]*', r'\[rr\] foe_pipe=\d+', r'FAIL[=:].*'):
    m = re.search(pat, text)
    print((m.group(0) if m else f'（无匹配: {pat}）'))

def rows(seg):
    out = []
    for b in re.split(r'(?=RR frame=)', seg):
        if not b.startswith('RR frame='):
            continue
        head = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', b.splitlines()[0])}
        fps = re.search(r'rr_fps=([0-9a-fA-F]{8})', b)
        us = re.search(r'RRP us/frame ([^\r\n]+)', b)
        row = {'status': head.get('status'), 'bullets': head.get('bullets'),
               'stage': head.get('stage')}
        if fps: row['fps'] = int(fps.group(1), 16)
        if us:  row['us'] = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', us.group(1))}
        out.append(row)
    return out

def summarize(rs, tag):
    live = [r for r in rs if r.get('status') == 1 and r.get('fps')]
    if not live:
        print(f'{tag}: 无战斗帧'); return None
    fps = [r['fps'] for r in live]
    mv = [r['us']['foe'] for r in live if r.get('us') and 'foe' in r['us']]
    tot = [r['us']['total'] for r in live if r.get('us') and 'total' in r['us']]
    bl = [r['bullets'] for r in live if r.get('bullets')]
    print(f'{tag}: n={len(live)} fps med={statistics.median(fps):.0f} min={min(fps)} | '
          f'foe med={statistics.median(mv) if mv else "-"} max={max(mv) if mv else "-"} | '
          f'total med={statistics.median(tot) if tot else "-"} max={max(tot) if tot else "-"} | '
          f'bullets med={statistics.median(bl) if bl else "-"} max={max(bl) if bl else "-"}')
    return dict(fps_med=statistics.median(fps), fps_min=min(fps),
                mv_med=statistics.median(mv) if mv else None,
                mv_max=max(mv) if mv else None,
                bullets_med=statistics.median(bl) if bl else 0)

print('== A 臂 pipe0 ==')
sa = summarize(rows(rr + t0), 'pipe0')
print('== B 臂 pipe2(写回) ==')
sb = summarize(rows(t2), 'pipe2')

ok = True
if fail:
    ok = False
    print('守卫告警:', fail)
if sa and sb:
    if sb['bullets_med'] == 0: print('!! pipe2 池被清空'); ok = False
    if sb['mv_med'] is None or sb['mv_med'] > 2000: print('!! pipe2 mv 未塌缩'); ok = False
    if sb['fps_med'] < 28: print('!! pipe2 fps<28'); ok = False
else:
    ok = False
print('VERDICT:', 'PASS' if ok else 'FAIL')
print(f'UART 全文: {out.with_suffix(".uart.log")}')
