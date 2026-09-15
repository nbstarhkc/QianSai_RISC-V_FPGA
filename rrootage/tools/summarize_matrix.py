"""Pool three hardware runs per configuration without averaging percentile values."""
import argparse
import json
import math
from pathlib import Path
import statistics
from analyze_perf import read

ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('directory',nargs='?',default='logs/perf_20260915/matrix_final')
args=ap.parse_args();root=Path(args.directory)
report=[]
lines=['|场景|扩展开关|三次均值(ms)|合并平均(ms)|P95(ms)|最大(ms)|耗时折算FPS|DMA AR/AW|缓存命中/加载|',
       '|---|---|---|---:|---:|---:|---:|---|---|']
for dense in (0,1):
    for ext in (0,1,3,7):
        sample=[];means=[];counts=[];cpu=[]
        for run in (1,2,3):
            path=root/f'dense{dense}_ext{ext}_run{run}.txt'
            rows,end,meta=read(path)
            if len(rows)!=240 or not end or 'ownership=0' not in end[0] or 'uf=0 err=0 ' not in end[0]:
                raise RuntimeError(f'Incomplete or invalid {path}')
            import re
            count={k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',end[0])}
            counts.append(count)
            timed=[v for f,v in rows.items() if 120<=f<=239 and f not in (120,161,221)]
            t=[v['total'] for v in timed];sample.extend(t);means.append(statistics.mean(t))
            cpu.extend(v['upd']+v['build'] for v in timed)
        sample.sort();mean=statistics.mean(sample)
        item=dict(scene='持续弹幕后半段' if dense else 'Boss爆炸',dense=dense,ext=ext,
                  samples=len(sample),runs_mean_us=means,mean_us=mean,
                  p95_us=sample[math.ceil(.95*len(sample))-1],max_us=max(sample),
                  frame_time_fps=1e6/mean,cpu_update_build_us=statistics.mean(cpu),counters=counts)
        report.append(item)
        c=counts[0]
        lines.append(f'|{item["scene"]}|{ext}|'+ '/'.join(f'{m/1000:.3f}' for m in means)+
                     f'|{mean/1000:.3f}|{item["p95_us"]/1000:.3f}|{item["max_us"]/1000:.3f}|{1e6/mean:.2f}|'+
                     f'{c["ar"]}/{c["aw"]}|{c["hits"]}/{c["miss"]}|')
(root/'summary.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
(root/'summary.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')
print('\n'.join(lines))
