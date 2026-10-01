import re, sys, statistics

path = sys.argv[1]
lines = open(path, encoding='utf-8', errors='replace').read().splitlines()

# Split into report blocks; each block starts at sim_ticks and carries fps + wrp2.
blocks = []
cur = {}
def flush(c):
    if 'fps' in c and 'wr' in c:
        blocks.append(c)
for ln in lines:
    m = re.search(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)', ln)
    if m:
        k, v = m.group(1), int(m.group(2), 16)
        if k == 'sim_ticks':
            flush(dict(cur)); cur = {}
        if k == 'fps':
            cur['fps'] = v
        elif k == 'wrp2':
            cur['wr'] = v
        elif k == 'enemies':
            cur['en'] = v
        elif k == 'scene':
            cur['scene'] = v
        elif k in ('cpf','eng','world_ticks','cpu','perf_ticks'):
            cur[k] = v
        elif re.match(r'p[0-9a-f]{2}$', k):
            cur[k] = v
flush(dict(cur))

# ms/frame at 100 MHz. p*/eng are 60-frame windowed counts (/60), cpf/world/cpu are per-frame.
ms_fields = ['eng','p00','p05','p15','p03','p0a','p04','p08','p1b','p07','p18','p01']
raw_fields = ['cpf','world_ticks','cpu','p17','p1f','p0d','p19','p1a','p0c','p0e']
fields = ['fps','cpf','eng','world_ticks','cpu',
          'p00','p01','p05','p15','p03','p0a','p04',
          'p08','p1b','p07','p18','p17','p1f','p0d','p19','p1a','p0c','p0e']

def summarize(state):
    bs = [b for b in blocks if b.get('wr')==state and b.get('en')==384
          and b.get('scene')==4 and 30 <= b.get('fps',0) <= 42]
    print('=== WRP2=%d  steady blocks=%d ===' % (state, len(bs)))
    if not bs:
        return
    for f in fields:
        vals = [b[f] for b in bs if f in b]
        if not vals:
            continue
        med = statistics.median(vals)
        if f == 'fps':
            print('  %-11s median=%5.2f  min=%d max=%d' % (f, med, min(vals), max(vals)))
        elif f in ms_fields:
            per = med/60.0/100000.0
            print('  %-11s median=%10.0f  (%6.3f ms/frame)' % (f, med, per))
        elif f in ('cpf','world_ticks','cpu'):
            print('  %-11s median=%10.0f  (%6.3f ms/frame)' % (f, med, med/100000.0))
        else:
            print('  %-11s median=%10d  min=%d max=%d' % (f, med, min(vals), max(vals)))
    print()

summarize(0)
summarize(1)
