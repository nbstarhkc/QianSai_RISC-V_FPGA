# Generate the static SVG figure and the Markdown table for the element-scene
# performance report (16x16 vs 14x14, 2026-10-21 board run).
from pathlib import Path

D16 = [(650,59),(750,59),(800,59),(850,59),(900,59),(950,59),(1000,58),(1050,58),
       (1100,57),(1150,57),(1200,57.5),(1250,55),(1300,55),(1400,53),(1450,53),
       (1500,53),(1550,52),(1600,51),(1700,47.5),(1750,48),(1800,47),(1850,46),
       (1950,45),(2000,43)]
D14 = [(650,59),(750,59),(800,59),(850,59),(900,59),(950,59),(1000,59),(1050,59),
       (1100,59),(1150,58),(1200,58),(1250,57),(1300,57),(1350,56),(1400,56),
       (1450,55),(1550,54),(1600,53),(1650,53),(1700,52),(1750,51),(1850,50),
       (1900,49),(1950,48),(2000,47)]

ROOT = Path(__file__).resolve().parent
FIG = ROOT / 'images' / 'perf-element-16-14.svg'
MD = ROOT / 'perf-element-20261021.md'

W, H = 900, 430
ml, mr, mt, mb = 74, 28, 58, 62
def X(n): return ml + (n - 600) / (2050 - 600) * (W - ml - mr)
def Y(f): return H - mb - (f - 35) / (62 - 35) * (H - mt - mb)

parts = []
a = parts.append
a(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" '
  f'font-family="Inter, Segoe UI, system-ui, sans-serif" role="img" aria-label="FPS versus on-screen bullets for 16x16 and 14x14">')
a('<title>Element boss scene: FPS vs on-screen bullets</title>')
a(f'<rect x="0" y="0" width="{W}" height="{H}" fill="#ffffff"/>')
a(f'<text x="{ml}" y="28" font-size="18" font-weight="600" fill="#111827">Element boss scene: FPS vs on-screen bullets</text>')
a(f'<text x="{ml}" y="46" font-size="12" fill="#6b7280">rRootage PERF · spiral · alpha=255 · 60-frame average · 2026-10-21 · Ti60F225 @100 MHz</text>')
# grid + y ticks
for f in (40, 45, 50, 55, 60):
    y = Y(f)
    a(f'<line x1="{ml}" y1="{y:.1f}" x2="{W-mr}" y2="{y:.1f}" stroke="#e5e7eb" stroke-width="1"/>')
    a(f'<text x="{ml-10}" y="{y+4:.1f}" font-size="11" text-anchor="end" fill="#6b7280">{f}</text>')
for n in range(600, 2001, 200):
    x = X(n)
    a(f'<line x1="{x:.1f}" y1="{mt}" x2="{x:.1f}" y2="{H-mb}" stroke="#f3f4f6" stroke-width="1"/>')
    a(f'<text x="{x:.1f}" y="{H-mb+20}" font-size="11" text-anchor="middle" fill="#6b7280">{n}</text>')
a(f'<text x="{(ml+W-mr)/2:.1f}" y="{H-16}" font-size="12" text-anchor="middle" fill="#111827">on-screen bullets</text>')
a(f'<text x="20" y="{(mt+H-mb)/2:.1f}" font-size="12" text-anchor="middle" fill="#111827" transform="rotate(-90 20 {(mt+H-mb)/2:.1f})">fps</text>')
# 60 fps line
y60 = Y(60)
a(f'<line x1="{ml}" y1="{y60:.1f}" x2="{W-mr}" y2="{y60:.1f}" stroke="#6b7280" stroke-dasharray="5 5" stroke-width="1.2"/>')
a(f'<text x="{W-mr}" y="{y60-6:.1f}" font-size="11" text-anchor="end" fill="#6b7280">60 fps</text>')
# crossing bands
for (a0, a1), col in (((950, 1000), '#2563eb'), ((1100, 1150), '#ea580c')):
    a(f'<rect x="{X(a0):.1f}" y="{mt}" width="{X(a1)-X(a0):.1f}" height="{H-mb-mt}" fill="{col}" opacity="0.10"/>')
    a(f'<text x="{X(a1)+4:.1f}" y="{H-mb-8}" font-size="11" fill="{col}">{a0}–{a1}</text>')
# series
for data, col, name in ((D16, '#2563eb', '16×16'), (D14, '#ea580c', '14×14')):
    pts = ' '.join(f'{X(n):.1f},{Y(f):.1f}' for n, f in data)
    a(f'<polyline points="{pts}" fill="none" stroke="{col}" stroke-width="2.4"/>')
    for n, f in data:
        a(f'<circle cx="{X(n):.1f}" cy="{Y(f):.1f}" r="3" fill="{col}"/>')
    n, f = data[-1]
    a(f'<text x="{X(n)-6:.1f}" y="{Y(f)-8:.1f}" font-size="12" text-anchor="end" fill="{col}">{name}</text>')
# legend
a(f'<circle cx="{ml+6}" cy="20" r="4" fill="#2563eb"/><text x="{ml+16}" y="24" font-size="12" fill="#374151">16×16 (0.40)</text>')
a(f'<circle cx="{ml+126}" cy="20" r="4" fill="#ea580c"/><text x="{ml+136}" y="24" font-size="12" fill="#374151">14×14 (0.35)</text>')
a('</svg>')
FIG.parent.mkdir(parents=True, exist_ok=True)
FIG.write_text('\n'.join(parts), encoding='utf-8')

# table
m16, m14 = dict(D16), dict(D14)
keys = sorted(set(m16) | set(m14))
rows = []
for k in keys:
    v16, v14 = m16.get(k), m14.get(k)
    r16 = ('%.1f' % (1000.0 / v16)) if v16 else '—'
    r14 = ('%.1f' % (1000.0 / v14)) if v14 else '—'
    rows.append(f'| {k} | {v16 if v16 is not None else "—"} | {v14 if v14 is not None else "—"} | {r16} | {r14} |')
table = '\n'.join(rows)

MD.write_text(f'''# 元素弹幕场景性能报告：16×16 与 14×14

**日期** 2026-10-21 · **平台** Ti60F225，Sapphire RV32IMFD @100 MHz · **帧缓冲** 640×360 ARGB8888
**固件** app 4,935,004 B（element 场景 + 自动标定）· **场景** rRootage PERF MODE（Boss 战 + 元素表弹幕）

## 1. 场景与方法

- Boss 战包装：正常关卡流程（Boss/自机/背景/HUD），Boss 的 BulletML 电池关闭；
- 弹幕：元素表（SoA/AoS 紧凑表），螺旋图案（44 臂），16×16 贴图，alpha=255，Color Keying 开启；
- 数量：自动标定从 600 → 2000，每 60 个逻辑帧 +50；每个目标保持约 1 s；
- 测量：`RRE` 每 60 帧输出 `n / target / size / pat / fps`；fps 为 60 帧窗口平均；
- 抓取：PC 通过 COM11 只读串口记录，脚本自动发键进入 PERF 并切换尺寸。

## 2. 结果

![16×16 vs 14×14：FPS vs 同屏弹数](images/perf-element-16-14.svg)

| 同屏弹数 | 16×16 fps | 14×14 fps | 16×16 帧时 (ms) | 14×14 帧时 (ms) |
|---:|---:|---:|---:|---:|
{table}

**60 fps 交点**（59→58 的台阶，±50 颗）：

| 尺寸 | 60 fps 交点 | 1000 颗时 | 2000 颗时 |
|---|---|---|---|
| 16×16 | **约 950~1000 颗** | 58 fps（17.2 ms） | 43 fps（23.3 ms） |
| 14×14 | **约 1100~1150 颗** | 59 fps（16.9 ms） | 47 fps（21.3 ms） |

## 3. 边际成本

- 16×16：1000→2000 颗，17.2→23.3 ms，约 **6.0 µs/颗**；
- 14×14：16.9→21.3 ms，约 **4.3 µs/颗**；
- 截距（固定开销）：16×16 约 11.2 ms，14×14 约 12.6 ms——这里的差异主要来自 vsync 锁定与背景/Boss/HUD 的固定段，不是弹幕本身。

**结论**：14×14 的 60 fps 极限比 16×16 高约 150 颗（+15%），边际成本低约 28%。16×16 先撞像素/采样墙。

## 4. 方法学说明与限制

- fps 是 60 帧窗口平均；**59 fps 表示 59.x，不是严格 16.67 ms**。严格 60 fps（16.67 ms）的交叉点会比表中的“59→58”再低约 50~100 颗；
- 表中每个点是一次 1 s 的稳态采样，不是 p99；同一点重复 2~4 次时取中位数（1200/1400/1700/2000 有重复）；
- 这是单次上板运行；场景稳定（固定 Boss 阶段、螺旋、元素表），但引擎 A/B 噪声约 ±1 fps；
- 10/8 px 的 60 fps 交点低于 600 颗（600 颗时 47/40 fps），本轮起点 600 太高，未纳入；
- 8/10 px 反而比 12/14 px 慢，说明小尺寸并没有降低每颗的固定提交/引擎开销——尺寸不是单调收益。

## 5. 更好的呈现方式建议

1. **主图**：FPS vs 同屏弹数 + 60 fps 线 + 交点区间（本报告图）；
2. **副图**：帧时 vs 弹数（斜率=边际成本，一眼看出 14/16 的差距）；
3. **原始表**：每个 +50 步的点，报告附录可直接引用；
4. **60 fps 包络**：横轴弹尺寸、纵轴 60 fps 最大弹数（本轮峰值在 12~14 px，16 约 950，10/8 低于 600）；
5. **稳定性**：同一 N 重复 5 次给 p50/p99/最差帧（本轮未采 p99，下一轮可加 `RRPX`）；
6. **归因**：同一 N 下 CPU/引擎/ringwait 分段（`RRP`），说明 1000 颗时墙在哪。

## 6. 复现

- 固件构建：`stream/scripts/build_firmware_soa.py --init`；
- 标定脚本：`tmp/auto_bench.py COM11 tmp/auto_bench.log`（自动进 PERF、切尺寸、跑 +50 步）；
- 原始日志：`tmp/auto_bench.log`（135 条 RRE 样本，含 16/14 全部步进）；
- 本次数据：16×16 与 14×14 的 24/25 个点，+50 步分辨率。
''', encoding='utf-8')
print('wrote', FIG)
print('wrote', MD)
