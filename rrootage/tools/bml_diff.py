#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""bml_diff.py — 定点 VM 与参考实现（原版 double）逐帧对拍。

用法：python tools/bml_diff.py [--frames 300] [--rank 0.5] [--mode normal]
输出：每个 barrage 一行 PASS/FAIL，README 式的汇总。

对拍口径：
  * 同一 XML / 参数 / rand 序列下，逐帧逐子弹比对 (x, y, d, spd, cnt, shapeType)
  * 只跳过首行 H（含 rank 的十进制打印，定点舍入会让它不同；rank 本身用可精确
    表示的值传入，如 0.5 / 0.25 / 0.75）
  * 参考实现用 tmp/vendor_review/rrootage/<mode>/<name>.xml
    定点实现用 sim/barrage/<mode>/<name>.bml
"""
import os
import subprocess
import sys
import glob

HERE = os.path.dirname(os.path.abspath(__file__))
ENGINE = os.path.dirname(HERE)
SIM = os.path.join(ENGINE, 'sim')
RR = os.path.abspath(os.path.join(HERE, '..', '..', '..', 'tmp', 'vendor_review', 'rrootage'))
REF = os.path.join(SIM, 'ref', 'ref_driver.exe')
FIX = os.path.join(SIM, 'fix_driver.exe')

MODES = ['normal', 'reversible', 'morph', 'simple', 'morph_heavy', 'psy']


def run(cmd):
    p = subprocess.run(cmd, capture_output=True)
    return p.stdout.decode('utf-8', 'replace').splitlines()


def main():
    args = sys.argv[1:]
    frames = 300
    rank = '0.5'
    only = None
    for i, a in enumerate(args):
        if a == '--frames':
            frames = int(args[i + 1])
        if a == '--rank':
            rank = args[i + 1]
        if a == '--mode':
            only = args[i + 1]

    total = 0
    passed = 0
    fails = []
    for mode in MODES:
        if only and mode != only:
            continue
        xmls = sorted(glob.glob(os.path.join(RR, mode, '*.xml')))
        for x in xmls:
            name = os.path.basename(x)
            bml = os.path.join(SIM, 'barrage', mode, name[:-4] + '.bml')
            if not os.path.exists(bml):
                fails.append((mode, name, 'missing .bml'))
                continue
            a = run([REF, x, rank, str(frames)])
            b = run([FIX, bml, rank, str(frames)])
            total += 1
            if len(a) < 2 or len(b) < 2:
                fails.append((mode, name, 'empty output ref=%d fix=%d' % (len(a), len(b))))
                continue
            da, db = a[1:], b[1:]
            if da == db:
                passed += 1
                print('PASS %-14s %s (%d lines)' % (mode, name, len(da)))
            else:
                # 找出第一个差异
                first = None
                for k in range(min(len(da), len(db))):
                    if da[k] != db[k]:
                        first = k
                        break
                if first is None:
                    detail = 'length differs %d vs %d' % (len(da), len(db))
                else:
                    detail = 'line %d:\n    ref %s\n    fix %s' % (first, da[first], db[first])
                fails.append((mode, name, detail))
                print('FAIL %-14s %s -> %s' % (mode, name, detail.split('\n')[0]))
    print()
    print('==== %d/%d identical (frames=%s rank=%s) ====' % (passed, total, frames, rank))
    for mode, name, detail in fails[:12]:
        print('---- %s/%s' % (mode, name))
        print('     ' + detail)
    return 0 if not fails else 1


if __name__ == '__main__':
    sys.exit(main())
