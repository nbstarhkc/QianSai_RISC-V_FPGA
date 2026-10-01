import re, sys, statistics

path = sys.argv[1]
want_wr = int(sys.argv[2]) if len(sys.argv) > 2 else 1
lines = open(path, encoding='utf-8', errors='replace').read().splitlines()

blocks, cur = [], {}
for ln in lines:
    m = re.search(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)', ln)
    if m:
        k, v = m.group(1), int(m.group(2), 16)
        if k == 'sim_ticks':
            if 'fps' in cur and cur.get('wr') == want_wr and cur.get('en') == 384 \
               and cur.get('scene') == 4 and 30 <= cur.get('fps', 0) <= 42:
                blocks.append(cur)
            cur = {}
        if k == 'fps': cur['fps'] = v
        elif k == 'wrp2': cur['wr'] = v
        elif k == 'enemies': cur['en'] = v
        elif k == 'scene': cur['scene'] = v
        elif re.match(r'p[0-9a-f]{2}$', k): cur[k] = v
if 'fps' in cur and cur.get('wr') == want_wr and cur.get('en') == 384 \
   and cur.get('scene') == 4 and 30 <= cur.get('fps', 0) <= 42:
    blocks.append(cur)

print('steady blocks wrp2=%d: %d' % (want_wr, len(blocks)))
def med(k):
    vals = [b[k] for b in blocks if k in b]
    return statistics.median(vals) if vals else 0.0

# 60-frame windowed counts -> per frame
fields = ['p03','p04','p05','p0c','p10','p11','p12','p13','p14','p15','p16','p1c','p1d','p01','p0a','p00']
pf = {f: med(f)/60.0 for f in fields}
for f in fields:
    print('  %s per-frame = %10.0f cycles  (%6.3f ms)' % (f, pf[f], pf[f]/100000.0))

print('--- derived ---')
print('  wide shared read burst len (p10/p1c)      = %5.1f beats  (%.0f B)' %
      (pf['p10']/max(1,pf['p1c']), pf['p10']/max(1,pf['p1c'])*16))
print('  narrow read burst len (p04/p0c, 32-bit?)  = %5.1f beats' % (pf['p04']/max(1,pf['p0c'])))
print('  read efficiency p10/(p10+p15)             = %5.1f %%' % (100*pf['p10']/max(1,pf['p10']+pf['p15'])))
print('  video share of wide read beats p11/(p10)  = %5.1f %%' % (100*pf['p11']/max(1,pf['p10'])))
print('  dma read beats p12, dma ar wait p13       = %.0f / %.0f' % (pf['p12'], pf['p13']))
print('  shared backpressure p16                   = %.0f (%.3f ms)' % (pf['p16'], pf['p16']/100000.0))
print('  wide read requests/frame p1c              = %.0f' % pf['p1c'])
print('  narrow read requests/frame p0c            = %.0f' % pf['p0c'])
