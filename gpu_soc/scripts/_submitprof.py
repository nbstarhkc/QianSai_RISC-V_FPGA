import re, sys, statistics
path=sys.argv[1]
blocks,cur=[],{}
for ln in open(path,encoding='utf-8',errors='replace'):
    m=re.search(r'([A-Za-z_][A-Za-z0-9_]*)=([0-9a-fA-F]+)',ln)
    if m:
        k,v=m.group(1),int(m.group(2),16)
        if k=='sim_ticks':
            if 'fps' in cur and cur.get('en')==384 and cur.get('scene')==4 and 30<=cur.get('fps',0)<=42:
                blocks.append(cur)
            cur={}
        if k=='fps':cur['fps']=v
        elif k=='enemies':cur['en']=v
        elif k=='scene':cur['scene']=v
        elif k in ('cpf','world_ticks','eng','cpu','apb','qwait','ncmd','nwr'):cur[k]=v
        elif k in ('p00','p0a','p0e','p05','p15'):cur[k]=v
if 'fps' in cur and cur.get('en')==384 and cur.get('scene')==4 and 30<=cur.get('fps',0)<=42:
    blocks.append(cur)
print('steady blocks:',len(blocks))
def med(k):
    x=[b[k] for b in blocks if k in b]
    return statistics.median(x) if x else 0.0
def ms(c):return c/100000.0
cpf=med('cpf');world=med('world_ticks');eng=med('eng');cpu=med('cpu')
apb=med('apb');qw=med('qwait');ncmd=med('ncmd');nwr=med('nwr')
p00=med('p00')/60.0;p0a=med('p0a')/60.0;p0e=med('p0e')/60.0
print('cpf        %8.3f ms  (fps %.1f)'%(ms(cpf),100000000.0/cpf))
print('world      %8.3f ms'%ms(world))
print('eng(rep)   %8.3f ms   cpu(rep) %8.3f ms'%(ms(eng),ms(cpu)))
print('p00 busy   %8.3f ms   p0e qact %8.3f ms   p0a pwait %8.3f ms'%(ms(p00),ms(p0e),ms(p0a)))
print('--- CPU submit (per frame) ---')
print('apb write  %8.3f ms   (config APB-store CPU time)'%ms(apb))
print('qwait      %8.3f ms   (CPU spins while 16-cmd queue full)'%ms(qw))
print('ncmd       %8.0f cmds/frame'%ncmd)
print('nwr        %8.0f APB writes/frame'%nwr)
print('APB writes/cmd      %.1f'%(nwr/max(1,ncmd)))
print('cycles per APB write %.1f'%(apb/max(1,nwr)))
print('apb time per cmd    %.0f cycles'%(apb/max(1,ncmd)))
print('apb  as %% of world  %.1f%%'%(100*apb/max(1,world)))
print('qwait as %% of world %.1f%%'%(100*qw/max(1,world)))
print('CPU non-APB non-qwait in world ~ %.3f ms'%ms(max(0,world-apb-qw)))
