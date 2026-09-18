import re,sys,statistics
path=sys.argv[1]
blocks,cur=[],{}
for ln in open(path,encoding='utf-8',errors='replace'):
    for m in re.finditer(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)',ln):
        k,v=m.group(1),int(m.group(2),16)
        if k=='sim_ticks':
            if cur.get('en')==384 and cur.get('scene')==4 and 25<=cur.get('fps',0)<=45:blocks.append(cur)
            cur={}
        if k=='fps':cur['fps']=v
        elif k=='enemies':cur['en']=v
        elif k=='scene':cur['scene']=v
        elif k in ('cpf','world_ticks','apb','qwait','door','bar','wterr','wsort','wshad','wbody','wproj','wfence','wmake','wsub'):cur[k]=v
        elif k in ('p00','p0a','p0e'):cur[k]=v
if cur.get('en')==384 and cur.get('scene')==4 and 25<=cur.get('fps',0)<=45:blocks.append(cur)
print('steady blocks:',len(blocks))
def med(k):
    x=[b[k] for b in blocks if k in b]
    return statistics.median(x) if x else 0.0
def ms(c):return c/100000.0
cpf=med('cpf');world=med('world_ticks')
p00=med('p00')/60.0;p0a=med('p0a')/60.0;p0e=med('p0e')/60.0
stages=[('terrain',med('wterr')),('sort',med('wsort')),('shadow',med('wshad')),
        ('body',med('wbody')),('projfx',med('wproj')),('fence',med('wfence'))]
print('cpf %.3f ms (fps %.1f)  world %.3f ms'%(ms(cpf),100000000.0/cpf,ms(world)))
print('p00 engine_busy %.3f ms  p0e qactive %.3f ms  p0a producer_wait %.3f ms'%(ms(p00),ms(p0e),ms(p0a)))
print('--- CPU wall-time per world subsection (includes overlap with engine) ---')
tot=0
for n,v in stages:
    print('  %-8s %8.3f ms  (%4.1f%% of world)'%(n,ms(v),100*v/max(1,world)));tot+=v
print('  %-8s %8.3f ms'%('SUM',ms(tot)))
calc=sum(v for n,v in stages if n!='fence')
print('CPU compute (excl fence) %.3f ms ; fence(drain wait) %.3f ms'%(ms(calc),ms(med('wfence'))))
print('apb %.3f ms  qwait %.3f ms  doorbell %.3f ms  fence(barrier) %.3f ms'%(ms(med('apb')),ms(med('qwait')),ms(med('door')),ms(med('bar'))))
print('affine make %.3f ms   hw submit %.3f ms'%(ms(med('wmake')),ms(med('wsub'))))
