#!/usr/bin/env python3
import subprocess
import sys
import re

def parse_perf_line(line):
    """从单行UART输出解析性能数据"""
    perf = {}
    for match in re.finditer(r'(\w+)=([0-9.]+)', line):
        key, val = match.groups()
        try:
            perf[key] = float(val)
        except:
            pass
    return perf if perf else None

print("=" * 80)
print("多敌人场景性能诊断 (实时)")
print("=" * 80)
print("\n连接到运行中的游戏，采样性能数据...")
print("（确保游戏仍在高敌人数量场景）\n")

# 连接并采样8秒
cmd = ['python3', 'scripts/dev.py', '--attach', '--observe', '8']
result = subprocess.run(cmd, capture_output=True, text=True, timeout=15)

output = result.stdout + result.stderr
lines = output.split('\n')

# 收集所有性能样本
samples = []
for line in lines:
    perf = parse_perf_line(line)
    if perf and 'cpf' in perf:
        samples.append(perf)

if not samples:
    print("未能采集性能数据")
    print("最后输出:")
    print(output[-1000:])
else:
    print(f"\n采集了 {len(samples)} 条完整报告\n")

    # 计算平均值
    avg = {}
    for key in ['cpf', 'nen', 'wlogic', 'wworld', 'whud', 'wbody', 'wshad', 'wsort',
                'p00', 'p01', 'p02', 'p03', 'p05', 'p08', 'p0a', 'p0c', 'p0f', 'p15']:
        values = [s.get(key, 0) for s in samples if key in s]
        if values:
            avg[key] = sum(values) / len(values)

    cpf = avg.get('cpf', 0)
    fps = 1000.0 / cpf if cpf > 0 else 0
    nen = avg.get('nen', 0)

    print("=" * 80)
    print("平均性能指标")
    print("=" * 80)

    print(f"\n【整体】")
    print(f"  cpf (帧时间): {cpf:.2f}ms")
    print(f"  FPS: {fps:.2f}")
    print(f"  敌人数: {nen:.0f}")

    print(f"\n【CPU阶段时间】")
    stages = ['wlogic', 'wworld', 'whud', 'wbody', 'wshad', 'wsort', 'wmake', 'wsub']
    for stage in stages:
        if stage in avg:
            pct = (avg[stage] / cpf * 100) if cpf > 0 else 0
            print(f"  {stage:8s}: {avg[stage]:7.2f}ms ({pct:5.1f}%)")

    print(f"\n【引擎占用率】")
    if 'p00' in avg:
        print(f"  engine_busy: {avg['p00']:.1f}%")
        print(f"    p05(读地址等待): {avg.get('p05', 0):.1f}%")
        print(f"    p15(DDR读饱和): {avg.get('p15', 0):.1f}%")
        print(f"    p03(读数据等待): {avg.get('p03', 0):.1f}%")
        print(f"    p0a(生产缓冲): {avg.get('p0a', 0):.1f}%")
        print(f"    p08/p0c/p02: {avg.get('p08', 0):.1f}% / {avg.get('p0c', 0):.1f}% / {avg.get('p02', 0):.1f}%")

    print(f"\n【诊断】")
    if fps < 50:
        print(f"WARNING: FPS {fps:.1f} 低于50\n")

        cpu_total = sum(avg.get(s, 0) for s in stages)
        cpu_pct = (cpu_total / cpf * 100) if cpf > 0 else 0
        engine_pct = 100 - cpu_pct

        print(f"CPU: {cpu_pct:.1f}% ({cpu_total:.2f}ms) | Engine: {engine_pct:.1f}%")

        # 找最长CPU阶段
        longest = max(((s, avg.get(s, 0)) for s in stages), key=lambda x: x[1])
        print(f"\nLongest CPU stage: {longest[0]} = {longest[1]:.2f}ms ({longest[1]/cpf*100:.1f}%)")

        if longest[0] == 'wworld':
            print("  -> Enemy transform/sort/shadow command generation")
        elif longest[0] == 'wbody':
            print("  -> Enemy collision/velocity updates")
        elif longest[0] == 'wlogic':
            print("  -> Game logic/AI/loot generation")
    else:
        print(f"OK: FPS {fps:.1f}\n")
