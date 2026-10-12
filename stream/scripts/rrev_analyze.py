"""[RREV] 分析：解析 rr_bench 的 UART 日志，把 14 个引擎事件按帧/报告周期归一，
判定引擎空转归属（SPDRAIN 饿死 vs FIFO 深度 vs 读写通道）。
用法: python stream/scripts/rrev_analyze.py <bench.uart.log>
"""
import re
import sys
from pathlib import Path

EV = ['busy', 'samp', 'cache', 'rwait', 'rdat', 'arb', 'wblk', 'wbeat',
      'waitb', 'awb', 'wpend', 'sfeed', 'arok', 'awok']

text = Path(sys.argv[1]).read_text(encoding='utf-8', errors='replace')
rows = []
for m in re.finditer(r'\[RREV\] ([^\r\n]+)', text):
    kv = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', m.group(1))}
    rows.append(kv)

print(f'{len(rows)} [RREV] samples')
for i, kv in enumerate(rows):
    ev = [kv.get(e, 0) for e in EV]
    wall = kv.get('wall_us', 0)          # 100ns ticks (CLINT)
    qcyc = kv.get('qcyc', 0)             # engine cycle counter delta
    busy = ev[0]
    tot = sum(ev[1:]) or 1
    print(f'[{i}] wall_t={wall} qcyc={qcyc} busy={busy} ' +
          ' '.join(f'{e}={v}({100*v//tot}%d)' if False else f'{e}={v}' for e, v in zip(EV[1:], ev[1:])))

if rows:
    # 报告周期合计（全部样本求和）：事件去向占比
    agg = {e: sum(kv.get(e, 0) for kv in rows) for e in EV}
    wall = sum(kv.get('wall_us', 0) for kv in rows)
    qcyc = sum(kv.get('qcyc', 0) for kv in rows)
    tot = sum(agg[e] for e in EV[1:]) or 1
    print('\n== aggregate over report cycles ==')
    for e in EV:
        print(f'{e:8s} {agg[e]:12d}  {100.0*agg[e]/tot:5.1f}%')
    print(f'wall_t   {wall:12d}  (100ns ticks)')
    print(f'qcyc     {qcyc:12d}  (engine cycles)')
    # 关键判据：busy 与 wall 的比 = 引擎忙占比；waitb+wpend = 写回等待；
    # rwait+rdat = DDR 读；sfeed = 采样供给；cache = 纹理装载
    print(f'\nbusy/wall_t = {100.0*busy/max(wall,1):.1f}%  (engine busy vs foe_draw wall)')
