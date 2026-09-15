# -*- coding: utf-8 -*-
"""列出指定函数体里调用的所有符号（找意外的昂贵调用：软浮点/64位库/memcpy/printf…）。

用法: python tools/dis_calls.py <函数名> [<函数名> ...]
读 tmp/game.dis（由 objdump -d 生成）。
"""
import re
import sys

src = open('tmp/game.dis', encoding='utf-8', errors='replace').read().splitlines()
pf = re.compile(r'^[0-9a-f]+ <([^>]+)>:')
sym = re.compile(r'#\s*[0-9a-f]+\s*<([^>]+)>')
want = set(sys.argv[1:])
cur = None
calls = {}
n = {}
for line in src:
    m = pf.match(line)
    if m:
        cur = m.group(1).split('+')[0]
        continue
    if cur in want and ('jal' in line or 'jalr' in line):
        m = sym.search(line)
        if not m:
            continue
        t = m.group(1).split('+')[0]
        if t.startswith('__') or t in ('memcpy', 'memset', 'printf', 'getenv'):
            calls.setdefault(cur, {})
            calls[cur][t] = calls[cur].get(t, 0) + 1
    if cur in want and ('jal' in line or 'jalr' in line):
        n[cur] = n.get(cur, 0) + 1
for f in sys.argv[1:]:
    d = calls.get(f, {})
    print('%-24s 调用点 %3d  可疑: %s' % (f, n.get(f, 0),
          ', '.join('%s×%d' % (k, v) for k, v in sorted(d.items())) or '（无）'))
