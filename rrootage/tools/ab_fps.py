# -*- coding: utf-8 -*-
"""A/B：同一段墙钟时间里比较两个 app 的真实 FPS（用扫描输出帧计数 fr 的增量）。

用法: python tools/ab_fps.py <appA.bin> <appB.bin> [每段秒数] [轮数]
流程：部署 A → 抓 fr/t → 部署 B → 抓 fr/t → 交替 [轮数] 次，打印均值。
运行前请确保板子在标题页（脚本会自己发方向键选 stage16 再回车开局）。
"""
import re
import statistics
import subprocess
import sys
import time

import serial

PORT = "COM11"
BIT = "board/outflow/riscv_hdmi.bit"


def deploy(app):
    subprocess.run([sys.executable, "tools/deploy_app.py", app, "--bit", BIT, "--secs", "6"],
                   capture_output=True, text=True)


def sample(secs, key_ticks=16):
    """开局（stage16）后采样 secs 秒，返回 (fps, 平均 build, 平均 sub)"""
    s = serial.Serial(PORT, 115200, timeout=0.3)
    buf = b""
    t0 = time.time()
    # 选 stage16：默认就是 16，直接回车开局
    time.sleep(0.5)
    s.write(b"\r")
    lines = []
    while time.time() - t0 < secs:
        try:
            d = s.read(65536)
        except Exception:
            try:
                s.close()
            except Exception:
                pass
            time.sleep(0.3)
            s = serial.Serial(PORT, 115200, timeout=0.3)
            continue
        if not d:
            continue
        buf += d
        while b"\n" in buf:
            raw, buf = buf.split(b"\n", 1)
            ln = raw.decode("ascii", "replace").replace("\r", "")
            if ln.strip():
                lines.append(ln)
    try:
        s.close()
    except Exception:
        pass
    fr = []
    bid = []
    sub = []
    for ln in lines:
        m = re.search(r"\bfr (\d+)\b", ln)
        t = re.search(r"tick (\d+)", ln)
        if m and t:
            fr.append((float(t.group(1)), float(m.group(1))))
        m2 = re.search(r"build (\d+) us", ln)
        if m2:
            bid.append(int(m2.group(1)))
        m3 = re.search(r"sub (\d+) us", ln)
        if m3:
            sub.append(int(m3.group(1)))
    # app 自己打的 fps 字段（渲染节奏，按 32 帧窗口统计）取中位数，比我自己换算稳
    fpss = []
    for ln in lines:
        m = re.search(r"fps (\d+)", ln)
        if m:
            fpss.append(int(m.group(1)))
    fps = statistics.median(fpss) if fpss else 0.0
    return fps, (statistics.mean(bid) if bid else 0), (statistics.mean(sub) if sub else 0)


def main():
    a, b = sys.argv[1], sys.argv[2]
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 10.0
    rounds = int(sys.argv[4]) if len(sys.argv) > 4 else 3
    ra, rb = [], []
    for i in range(rounds):
        for tag, app, acc in (("A", a, ra), ("B", b, rb)):
            deploy(app)
            fps, bid, sub = sample(secs)
            acc.append(fps)
            print("  轮%d %s: %.2f FPS  build %.0f us  sub %.0f us" % (i + 1, tag, fps, bid, sub))
            time.sleep(1.0)
    print("A(%s) 均值 %.2f FPS   B(%s) 均值 %.2f FPS"
          % (a.split('/')[-1], statistics.mean(ra), b.split('/')[-1], statistics.mean(rb)))


main()
