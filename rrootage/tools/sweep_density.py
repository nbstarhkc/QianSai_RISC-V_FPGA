# -*- coding: utf-8 -*-
"""逐关实测弹幕密度（给"最炫关卡"标金用）。

对每个模式(0..5) × 每关(0..39) 跑一次 PC 仿真，统计：
  peak_blt  场上子弹峰值（最关键的"满天飞"指标）
  mean_blt  平均在场弹数
  peak_frag 碎片峰值（爆炸激烈程度）
输出 CSV: tmp/density_sweep.csv  （模式,关卡,峰值弹,均值弹,峰值碎片,帧数）
用法: python tools/sweep_density.py [frames] [jobs]
"""
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

FRAMES = int(sys.argv[1]) if len(sys.argv) > 1 else 320
JOBS = int(sys.argv[2]) if len(sys.argv) > 2 else 6
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, 'sim', 'frame_sim.exe')
OUT = os.path.join(ROOT, 'tmp', 'density_sweep.csv')


def run_one(mode, stage):
    cmd = [EXE, os.path.join(ROOT, 'sim', 'barrage'), str(FRAMES), str(stage), str(mode),
           '--stride', '1']
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=600, cwd=ROOT)
    except subprocess.TimeoutExpired:
        return (mode, stage, -1, -1, -1, 0)
    peak_b = mean_b = peak_f = 0
    n = 0
    for ln in r.stdout.splitlines():
        if ln.startswith('#') or ln.startswith('['):
            continue
        parts = ln.split()
        if len(parts) < 8 or not parts[0].isdigit():
            continue
        b, f = int(parts[1]), int(parts[2])
        peak_b = max(peak_b, b)
        peak_f = max(peak_f, f)
        mean_b += b
        n += 1
    return (mode, stage, peak_b, (mean_b // n if n else 0), peak_f, n)


def main():
    tasks = [(m, s) for m in range(6) for s in range(40)]
    rows = []
    with ThreadPoolExecutor(max_workers=JOBS) as ex:
        for i, row in enumerate(ex.map(lambda t: run_one(*t), tasks)):
            rows.append(row)
            if (i + 1) % 20 == 0:
                print('  %d/%d 完成' % (i + 1, len(tasks)), flush=True)
    rows.sort()
    with open(OUT, 'w', encoding='utf-8') as f:
        f.write('mode,stage,peak_blt,mean_blt,peak_frag,frames\n')
        for r in rows:
            f.write('%d,%d,%d,%d,%d,%d\n' % r)
    print('写出', OUT)
    # 每个模式的前 5 名（按峰值弹数，碎片做次级）
    for m in range(6):
        sub = sorted([r for r in rows if r[0] == m], key=lambda r: (-r[2], -r[4]))
        print('模式 %d 最密前 5: %s' % (m, ', '.join('关%d(弹%d/碎%d)' % (r[1], r[2], r[4]) for r in sub[:5])))


main()
