# -*- coding: utf-8 -*-
"""从 objdump 反汇编里统计：哪些应用函数调用了软浮点/64 位库（RV32 上每次 ~2000 周期）。"""
import collections
import re
import sys

src = open('tmp/game.dis', encoding='utf-8', errors='replace').read().splitlines()
pf = re.compile(r'^[0-9a-f]+ <([^>]+)>:')
sym = re.compile(r'#\s*[0-9a-f]+\s*<([^>]+)>')
SOFT = re.compile(r'^__(add|sub|mul|div|eq|lt|le|gt|ge|ne|unord|fix|float|trunc|extend|'
                  r'nesf|nedf|gesf|ledf|ltsf|gtsf|eqsf|lesf|unsf|cmp|divdi|moddi|udivdi|'
                  r'multi3|ashldi|ashrdi|lshrdi|ieee754|mulsi3)')
cur = None
soft = collections.Counter()
who = collections.defaultdict(collections.Counter)
for line in src:
    m = pf.match(line)
    if m:
        cur = m.group(1)
        continue
    if ('jal' in line or 'jalr' in line):
        m = sym.search(line)
        if not m or not cur:
            continue
        t = m.group(1).split('+')[0]
        if SOFT.match(t) and not SOFT.match(cur):
            soft[cur] += 1
            who[cur][t] += 1
print('=== 应用函数里静态调用软浮点/64 位库的点数 ===')
for f, c in soft.most_common(20):
    print('%4d  %-26s %s' % (c, f, ', '.join('%s x%d' % (k, v) for k, v in who[f].most_common(3))))
if not soft:
    print('（无）')
