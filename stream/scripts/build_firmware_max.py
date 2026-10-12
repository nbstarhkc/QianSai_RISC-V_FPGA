#!/usr/bin/env python3
"""stream 最大性能固件构建入口。

1. 生成 foe_sim_soa.c（dense live + 僵尸 BML 跳过）
2. 仍产标准 game_center 镜像（APB/像素不变）
3. stream 热路径对象：rr_rt / foe_soa / entity_soa / draw_submit
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

subprocess.run([sys.executable, str(ROOT / 'stream/scripts/gen_foe_soa.py')], check=True)
soa = ROOT / 'stream/firmware/foe_sim_soa.c'
print('stream hot path ready:')
print(f'  foe_sim_soa.c  dense+no-zombie  ({soa.stat().st_size} B)')
print('  rr_rt.c        dense/cmd/emit/collide/hitset')
print('  foe_soa.c      FoeHot<->SoA')
print('  entity_soa.c   Frag/Shot SoA')
print('  draw_submit.c  d2_shape 同表达式')
print('集成：build_firmware.py 的 rrootage/foe_sim.c 换成 foe_sim_soa.c')
subprocess.run([sys.executable, str(ROOT / 'scripts/build_firmware.py'), *sys.argv[1:]],
               cwd=ROOT, check=True)
print('firmware max ok')
