import re,sys,statistics
path=sys.argv[1]
blocks,cur=[],{}
for ln in open(path,encoding='utf-8',errors='replace'):
    m=re.search(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)',ln)
    if m:
        k,v=m.group(1),int(m.group(2),16)
        if k=='sim_ticks':
            if cur.get('en')==384 and cur.get('scene')==4 and 30<=cur.get('fps',0)<=42:blocks.append(cur)
            cur={}
        if k=='fps':cur['fps']=v
        elif k=='enemies':cur['en']=v
        elif k=='scene':cur['scene']=v
        elif re.match(r'c[0-7]$',k):cur[k]=v
        elif k in ('sim_ticks','world_ticks','hud_ticks','flush_ticks','wait_ticks','trail_ticks','cpu','cpf'):cur[k]=v
if cur.get('en')==384 and cur.get('scene')==4 and 30<=cur.get('fps',0)<=42:blocks.append(cur)
print('steady blocks:',len(blocks))
def med(k):
    x=[b[k] for b in blocks if k in b]
    return statistics.median(x) if x else 0.0
for k in ['cpf','sim_ticks','world_ticks','hud_ticks','flush_ticks','wait_ticks','trail_ticks','cpu']:
    print('  %-11s %8.3f ms'%(k,med(k)/100000.0))
print('--- kit_cpu_cycles c0..c7 (per frame) ---')
tot=0
for i in range(8):
    v=med('c%d'%i);tot+=v
    print('  c%d = %8.3f ms'%(i,v/100000.0))
print('  sum c0..c7 = %.3f ms'%(tot/100000.0))
