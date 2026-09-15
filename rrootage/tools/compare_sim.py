#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""compare_sim.py — 阶段③b：把仿真渲染与原版截图并排 + 量化对比。

用法：
  python tools/compare_sim.py <sim.png> <orig.png> <out_prefix>

产出：
  <prefix>_side.png    左右并排（左=仿真，右=原版截图）
  <prefix>_overlay.png 半透明叠加（看构图是否对齐）
  以及 stdout 的统计对比（亮度/色彩分布/内容占比/分区亮度）
口径说明：原版截图是玩家实时游玩的一帧（布局由当时的 RNG 与操作决定），
所以**不能逐像素 diff**；能比的是"统计特征 + 构图对齐"（boss 位置、场地边界、
色彩量级、弹幕所占亮度比例）。逐像素 diff 留给同种子同布局的场景。
"""
import os
import sys

import numpy as np
from PIL import Image


def stats(im, name):
    a = np.array(im.convert('RGB')).astype(int)
    field = a[:, 160:480]
    bg_corner = a[0:5, 0:5].reshape(-1, 3).mean(axis=0)
    nonbg = (np.abs(field - bg_corner).sum(axis=2) > 40)
    out = {}
    out['name'] = name
    out['total_light'] = int(field.sum())
    out['mean'] = float(field.mean())
    out['nonbg_px'] = int(nonbg.sum())
    out['nonbg_ratio'] = float(nonbg.mean())
    # 色系（原版子弹四色 + 激光青 + 白/黄线框）
    out['bullet_like'] = int(sum((np.abs(field - np.array(c)).sum(axis=2) < 120).sum()
                                 for c in [(180, 100, 50), (100, 100, 140),
                                           (150, 100, 120), (100, 120, 150)]))
    out['cyan_like'] = int((np.abs(field - np.array([0, 220, 220])).sum(axis=2) < 280).sum())
    out['bright_like'] = int(((field[:, :, 0] > 170) & (field[:, :, 1] > 170)).sum())
    out['bands'] = [float(a[y:y + 80, 160:480].mean()) for y in range(0, 480, 80)]
    return out


def show(s):
    print('%-14s 总亮=%9d 均值=%6.2f 非背景=%7d(%.1f%%) 弹色=%6d 青=%5d 亮线=%5d' % (
        s['name'], s['total_light'], s['mean'], s['nonbg_px'],
        s['nonbg_ratio'] * 100, s['bullet_like'], s['cyan_like'], s['bright_like']))
    print('               分区亮度: ' + ' '.join('%.1f' % b for b in s['bands']))


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 2
    sim_p, orig_p, prefix = sys.argv[1], sys.argv[2], sys.argv[3]
    sim = Image.open(sim_p)
    orig = Image.open(orig_p)
    if orig.size != sim.size:
        orig = orig.resize(sim.size, Image.NEAREST)
    ss, os_ = stats(sim, 'sim'), stats(orig, 'orig')
    show(ss)
    show(os_)

    w, h = sim.size
    side = Image.new('RGB', (w * 2 + 8, h), (30, 30, 30))
    side.paste(sim, (0, 0))
    side.paste(orig, (w + 8, 0))
    side.save(prefix + '_side.png')
    ov = Image.blend(sim.convert('RGB'), orig.convert('RGB'), 0.5)
    ov.save(prefix + '_overlay.png')
    print('saved %s_side.png / %s_overlay.png' % (prefix, prefix))
    return 0


if __name__ == '__main__':
    sys.exit(main())
