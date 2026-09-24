#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""rRootage 公平 A/B：同关（stage 0 NORMAL）、同输入、同时长，量分节耗时。

  A = 我原来的版本（blit_dma_v2 引擎，帧缓冲 640×480，游戏原生尺寸）
  B = 合并版（同伴引擎，帧缓冲 640×360 内部 2× 放大，游戏按 3/4 缩放）

两版的分节名是同名的（他移植了我的 profiler）：bg/boss/laser/frag/ship/bullet/hud，
所以可以逐项直接对比。帧级分段名不同，映射见 SEG_MAP。

用法：
  python tools/ab_rrootage.py --which A --seconds 35
  python tools/ab_rrootage.py --which B --seconds 35
  python tools/ab_rrootage.py --compare
"""
import argparse
import json
import os
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'logs' / 'ab_rrootage'
PGM = r'D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat'
PROFILE = 'Generic Board Profile Using FT4232H'
PORT = 'COM11'
MERGED = ROOT / 'tmp' / 'merged_review'          # 同伴合并版工作树
EFINITY = r'D:\Efinity\2026.1'

CONF = {
    'A': dict(bit=ROOT / 'board' / 'outflow' / 'riscv_hdmi.bit',
              app=ROOT / 'firmware' / 'build' / 'ab_stage0.bin', baud=115200,
              label='我的版本 (blit_dma_v2, 640x480 原生)'),
    'B': dict(bit=MERGED / 'outflow' / 'riscv_hdmi.bit',
              app=MERGED / 'firmware' / 'build' / 'blit.bin', baud=230400,
              label='合并版 (同伴引擎, 640x360 + 3/4 缩放)'),
}


# ---------------------------------------------------------------- JTAG
def jtag_url():
    out = subprocess.run(['cmd', '/d', '/c', PGM, '--list_usb'], capture_output=True,
                         text=True, errors='replace', timeout=120).stdout
    m = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', out)
    if len(m) != 1:
        raise SystemExit('找不到唯一的 FT4232H 通道 B')
    return m[0]


def jtag_program(bit):
    r = subprocess.run(['cmd', '/d', '/c', PGM, str(bit), '-m', 'jtag', '--url', jtag_url(),
                        '--board_profile', PROFILE, '--jtag_clock_freq', '6000000'],
                       capture_output=True, text=True, errors='replace', timeout=300)
    ok = 'finished with JTAG programming' in (r.stdout + r.stderr)
    print('JTAG 灌 %s: %s' % (Path(bit).name, 'PASS' if ok else 'FAIL'), flush=True)
    return ok


# ---------------------------------------------------------------- 部署
def uart_send_app(ser, path):
    """我的 loader 的 APP1 协议：'R' + 'APP1' + len + data + checksum"""
    data = Path(path).read_bytes()
    frame = b'R' + b'APP1' + len(data).to_bytes(4, 'little') + data + \
            sum(data).to_bytes(4, 'little')
    print('发送 APP1 %d B ...' % len(data), flush=True)
    ser.write(frame)
    ser.flush()


def load_his_app():
    """同伴的部署：OpenOCD 直写 DDR（不写 Flash）"""
    env = dict(os.environ, EFINITY_HOME=EFINITY)
    r = subprocess.run([sys.executable, 'scripts/dev.py', '--no-build', '--boot',
                        '--observe', '0', '--port', PORT],
                       cwd=str(MERGED), env=env, capture_output=True, text=True,
                       errors='replace', timeout=600)
    out = r.stdout + r.stderr
    print('同伴 dev.py: rc=%d' % r.returncode, flush=True)
    tail = [l for l in out.splitlines() if l.strip()][-6:]
    print('\n'.join('  ' + l[:110] for l in tail), flush=True)
    return r.returncode == 0


# ---------------------------------------------------------------- 抓取
def nav(ser, stage):
    """标题页就是选关页：同一套键（d=同段内下一关, s=下一段）导航到指定关卡。"""
    if stage is None:
        print('  导航：不做（默认关卡）', flush=True)
        return
    same = 10                      # SAME_RANK_STAGE_NUM
    right, down = stage % same, stage // same
    print('  导航到关卡 %d：右 %d 次 + 下 %d 次' % (stage, right, down), flush=True)
    for _ in range(right):
        ser.write(b'd'); ser.flush(); time.sleep(0.25)
    for _ in range(down):
        ser.write(b's'); ser.flush(); time.sleep(0.25)
    time.sleep(1.5)
    ser.read(65536)


def capture(ser, seconds, until=None, timeout=40):
    buf = bytearray()
    t0 = time.time()
    while time.time() - t0 < timeout:
        d = ser.read(8192)
        if d:
            buf += d
            if until and until in buf:
                break
    print('已就绪，采集 %g 秒 ...' % seconds, flush=True)
    t0 = time.time()
    while time.time() - t0 < seconds:
        d = ser.read(16384)
        if d:
            buf += d
    return bytes(buf).decode('utf-8', 'replace')


# ---------------------------------------------------------------- 解析
NUM = r'(-?\d+)'


def _ints(pat, text):
    return [int(x) for x in re.findall(pat, text)]


def parse_A(text):
    """我的格式（逐字段提取，比整行正则稳）：
         [rr] tick N nf N tps N st N ... cmds N ... upd N us build N us sub N us pres N us ... uf N fr N fps N
         [rr]  sec us: bg .. boss .. laser .. frag .. ship .. bullet .. hud ..
         [rr]  upd sec us: ship .. boss .. foe .. frag .. bg .. menu .."""
    def one(line, key, unit=''):
        m = re.search(re.escape(key) + r'\s+(-?\d+)' + unit, line)
        return int(m.group(1)) if m else None
    rows = []
    for line in text.splitlines():
        if '[rr] tick ' not in line:
            continue
        d = dict(tick=one(line, 'tick'), st=one(line, 'st'), stg=one(line, 'stg'),
                 cmds=one(line, 'cmds'),
                 upd=one(line, 'upd', r'\s+us'), build=one(line, 'build', r'\s+us'),
                 sub=one(line, 'sub', r'\s+us'), pres=one(line, 'pres', r'\s+us'),
                 uf=one(line, 'uf'), fps=one(line, 'fps'))
        if None not in (d['tick'], d['fps']):
            rows.append(d)
    secs = []
    for m in re.finditer(r'\[rr\]  sec us: ([^\r\n]+)', text):
        d = {k: int(v) for k, v in re.findall(r'(\w+) (\d+)', m.group(1))}
        if d:
            secs.append(d)
    upd = []
    for m in re.finditer(r'\[rr\]  upd sec us: ([^\r\n]+)', text):
        d = {k: int(v) for k, v in re.findall(r'(\w+) (\d+)', m.group(1))}
        if d:
            upd.append(d)
    return rows, secs, upd


def parse_B(text):
    """同伴格式：RR frame=.. logic=.. status=..   （rr_fps=xxxxxxxx 十六进制）
                 RRP us/frame bg=.. boss=.. laser=.. frag=.. ship=.. bullet=.. hud=..
                              ... engine=.. ringwait=..
                 RRL us/frame poll=.. logic=.. render=.. pace=.. sections=.. total=.."""
    rows = []
    for blk in re.split(r'(?=RR frame=)', text):
        if not blk.startswith('RR frame='):
            continue
        head = blk.splitlines()[0]
        d = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', head)}
        f = re.search(r'rr_fps=([0-9a-fA-F]{8})', blk)
        if f:
            d['fps'] = int(f.group(1), 16)
        rows.append(d)
    secs, lvl = [], []
    for m in re.finditer(r'RRP us/frame bg=' + NUM + r' boss=' + NUM + r' laser=' + NUM +
                         r' frag=' + NUM + r' ship=' + NUM + r' bullet=' + NUM +
                         r' hud=' + NUM + r' drain=' + NUM + r' menu=' + NUM +
                         r' player=' + NUM + r' bossup=' + NUM + r' foe=' + NUM +
                         r' fragup=' + NUM + r' present=' + NUM + r' engine=' + NUM +
                         r' ringwait=' + NUM, text):
        v = [int(x) for x in m.groups()]
        secs.append(dict(bg=v[0], boss=v[1], laser=v[2], frag=v[3], ship=v[4],
                         bullet=v[5], hud=v[6], drain=v[7], menu=v[8], player=v[9],
                         bossup=v[10], foe=v[11], fragup=v[12], present=v[13],
                         engine=v[14], ringwait=v[15]))
    for m in re.finditer(r'RRL us/frame poll=' + NUM + r' logic=' + NUM + r' render=' + NUM +
                         r' pace=' + NUM + r' sections=' + NUM + r' total=' + NUM, text):
        v = [int(x) for x in m.groups()]
        lvl.append(dict(poll=v[0], logic=v[1], render=v[2], pace=v[3],
                        sections=v[4], total=v[5]))
    return rows, secs, lvl


def med(xs):
    return int(statistics.median(xs)) if xs else None


def summarize(which, text, seconds):
    rows, secs, lvl = (parse_A if which == 'A' else parse_B)(text)
    combat = [r for r in rows if r.get('st', r.get('status')) == 1 and r.get('fps', 0) > 0]
    fps = [r['fps'] for r in combat]
    out = dict(which=which, label=CONF[which]['label'], seconds=seconds,
               samples=len(combat), telemetry_lines=len(rows))
    if fps:
        out['fps'] = dict(min=min(fps), median=med(fps), max=max(fps))
    if secs:
        keys = [k for k in secs[0] if any(s.get(k) is not None for s in secs)]
        out['sections_us'] = {k: med([s[k] for s in secs if k in s]) for k in keys}
    if lvl:
        keys = list(lvl[0])
        out['frame_us'] = {k: med([s[k] for s in lvl if k in s]) for k in keys}
    if which == 'A' and combat:
        out['frame_us'] = dict(upd=med([r['upd'] for r in combat]),
                               build=med([r['build'] for r in combat]),
                               sub=med([r['sub'] for r in combat]),
                               pres=med([r['pres'] for r in combat]))
        out['cmds'] = med([r['cmds'] for r in combat])
        out['uf'] = max([r['uf'] for r in combat])
    return out


# ---------------------------------------------------------------- 主流程
def run(which, seconds, nav_stage=None):
    c = CONF[which]
    OUT.mkdir(parents=True, exist_ok=True)
    if not Path(c['bit']).exists():
        raise SystemExit('缺少位流 %s（B 要先编：见 README）' % c['bit'])
    if not Path(c['app']).exists():
        raise SystemExit('缺少应用 %s' % c['app'])
    print('=== 版本 %s：%s ===' % (which, c['label']))
    if not jtag_program(c['bit']):
        raise SystemExit(1)
    time.sleep(1.0)

    ser = serial.Serial(PORT, c['baud'], timeout=0.05)
    try:
        if which == 'A':
            uart_send_app(ser, c['app'])
            boot = capture(ser, 0, until=b'[rr] CAL:', timeout=90)
            print('  启动: %s' % [l for l in boot.splitlines() if 'CAL:' in l][:1])
            ser.write(b'\r')                      # 标题 → 开始（stage 0 NORMAL）
            time.sleep(2.0)
            ser.read(65536)
        else:
            ser.close()
            if not load_his_app():
                raise SystemExit('同伴 dev.py 装载失败')
            time.sleep(1.0)
            ser = serial.Serial(PORT, c['baud'], timeout=0.05)
            capture(ser, 0, until=b'GC hub', timeout=60)
            ser.write(b'5')                       # 大厅 → rRootage
            capture(ser, 0, until=b'[rr] ready', timeout=40)
            nav(ser, nav_stage)
            ser.write(b'f')                       # 开始
            time.sleep(2.0)
            ser.read(65536)
        text = capture(ser, seconds)
    finally:
        try:
            ser.close()
        except Exception:
            pass

    (OUT / ('%s.uart.log' % which)).write_text(text, encoding='utf-8', errors='replace')
    res = summarize(which, text, seconds)
    (OUT / ('%s.json' % which)).write_text(json.dumps(res, indent=2, ensure_ascii=False) + '\n',
                                           encoding='utf-8')
    print(json.dumps(res, indent=2, ensure_ascii=False))
    return res


SEG_MAP = [('引擎等待', 'sub', 'ringwait'), ('引擎(总)', None, 'engine')]


def compare():
    a = json.loads((OUT / 'A.json').read_text(encoding='utf-8'))
    b = json.loads((OUT / 'B.json').read_text(encoding='utf-8'))
    print('=' * 74)
    print('rRootage 公平 A/B（stage 0 NORMAL，同输入同时长）')
    print('=' * 74)
    print('%-22s %14s %14s' % ('', 'A 我的版本', 'B 合并版'))
    print('%-22s %14s %14s' % ('配置', '640x480 原生', '640x360 + 3/4缩放'))
    for k in ('samples',):
        print('%-22s %14s %14s' % (k, a.get(k), b.get(k)))
    for k in ('min', 'median', 'max'):
        print('%-22s %14s %14s' % ('fps ' + k, a.get('fps', {}).get(k), b.get('fps', {}).get(k)))
    print('-' * 74)
    print('分节（中位 µs，同名可比）')
    keys = ['bg', 'boss', 'laser', 'frag', 'ship', 'bullet', 'hud']
    sa, sb = a.get('sections_us', {}), b.get('sections_us', {})
    for k in keys:
        va, vb = sa.get(k), sb.get(k)
        d = '' if (va is None or vb is None) else '   Δ%+d' % (vb - va)
        print('  %-20s %14s %14s%s' % (k, va, vb, d))
    print('-' * 74)
    print('帧级分段（中位 µs，口径不同，只做参考）')
    fa, fb = a.get('frame_us', {}), b.get('frame_us', {})
    def look(d, sec, k):
        if k is None:
            return '—'
        return d.get(k, sec.get(k, '—'))
    for label, ka, kb in SEG_MAP:
        print('  %-20s %14s %14s' % (label, look(fa, sa, ka), look(fb, sb, kb)))
    for k in ('upd', 'build', 'pres'):
        print('  %-20s %14s %14s' % (k, fa.get(k), '—'))
    for k in ('poll', 'logic', 'render', 'pace', 'total'):
        print('  %-20s %14s %14s' % (k, '—', fb.get(k)))
    print('-' * 74)
    print('每帧命令数        %14s %14s' % (a.get('cmds'), '—'))
    print('欠载 uf 最大      %14s %14s' % (a.get('uf'), '—'))
    print()
    print('注意：两版的画面尺寸不同（A 原生 640×480；B 内部 640×360 且游戏 3/4 缩放），')
    print('      所以"单位像素成本"才是可比量，绝对像素数不可比。')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--which', choices=['A', 'B'])
    ap.add_argument('--seconds', type=float, default=35.0)
    ap.add_argument('--nav-stage', type=int, default=None,
                    help='先在标题页(即选关页)导航到这个关卡再开始；两版用同一套导航键')
    ap.add_argument('--compare', action='store_true')
    a = ap.parse_args()
    if a.compare:
        compare()
    elif a.which:
        run(a.which, a.seconds, a.nav_stage)
    else:
        ap.error('要 --which A|B 或 --compare')


if __name__ == '__main__':
    main()
