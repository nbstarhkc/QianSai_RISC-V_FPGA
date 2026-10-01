import re, sys, statistics

path = sys.argv[1]
lines = open(path, encoding='utf-8', errors='replace').read().splitlines()

# Split into report blocks terminated by a 'HW fps=' line. Accumulate key=hex fields.
blocks = []
cur = {}
def flush(c):
    if 'fps' in c and 'nmf' in c:
        blocks.append(c)
for ln in lines:
    m = re.search(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)', ln)
    if m:
        k, v = m.group(1), int(m.group(2), 16)
        if k == 'sim_ticks':       # first field of each report block
            flush(dict(cur)); cur = {}
        if k == 'fps':
            cur['fps'] = v
        elif k == 'noMidFence':
            cur['nmf'] = v
        elif k == 'enemies':
            cur['en'] = v
        elif k == 'scene':
            cur['scene'] = v
        elif k in ('cpf','eng','world_ticks','cpu','perf_ticks'):
            cur[k] = v
        elif re.match(r'p[0-9a-f]{2}$', k):
            cur[k] = v
if 'fps' in cur and 'nmf' in cur: blocks.append(cur)

fields = ['fps','cpf','eng','world_ticks','cpu','p00','p05','p15','p03','p0a','p0c','p04','p08','p1b']
for state in (1, 0):
    bs = [b for b in blocks if b.get('nmf')==state and b.get('en')==384
          and b.get('scene')==4 and 30 <= b.get('fps',0) <= 40]
    print('=== noMidFence=%d  steady blocks=%d ===' % (state, len(bs)))
    if not bs: continue
    for f in fields:
        vals = [b[f] for b in bs if f in b]
        if not vals: continue
        med = statistics.median(vals); mn = min(vals); mx = max(vals)
        if f == 'fps':
            print('  %-10s median=%5.1f  min=%d max=%d  mean=%5.2f' %
                  (f, med, mn, mx, statistics.mean(vals)))
        elif f in ('cpf','eng','world_ticks','cpu','p00','p05','p15','p03','p0a'):
            # per-frame cycles -> ms at 100 MHz; p*/eng are 60-frame windowed counts, divide by 60
            per = med/60.0/100000.0 if f.startswith('p') or f=='eng' else med/100000.0
            print('  %-10s median=%10.0f  (%6.3f ms/frame)  min=%d max=%d' %
                  (f, med, per, mn, mx))
        else:
            print('  %-10s median=%10d  min=%d max=%d' % (f, med, mn, mx))
    print()
