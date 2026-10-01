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
        elif k in ('cpf','world_ticks','wmake','wsub','wshad','wbody','idf'):cur[k]=v
if cur.get('en')==384 and cur.get('scene')==4 and 25<=cur.get('fps',0)<=45:blocks.append(cur)

def ms(c):return c/100000.0
for grp in (1,0):
    xs=[b for b in blocks if b.get('idf')==grp]
    if not xs:
        print('idf=%d: no blocks'%grp);continue
    def med(k):
        v=[b[k] for b in xs if k in b]
        return statistics.median(v) if v else 0.0
    print('idf=%d (identity u/v shift %s): n=%d blocks'%(grp,'ON ' if grp else 'OFF',len(xs)))
    print('   fps %.2f   cpf %.3f ms   world %.3f ms'%(100000000.0/med('cpf'),ms(med('cpf')),ms(med('world_ticks'))))
    print('   wmake %.3f ms   wsub %.3f ms   wshad %.3f ms   wbody %.3f ms'%(
        ms(med('wmake')),ms(med('wsub')),ms(med('wshad')),ms(med('wbody'))))
on=[b for b in blocks if b.get('idf')==1];off=[b for b in blocks if b.get('idf')==0]
if on and off:
    dm=ms(statistics.median([b['wmake'] for b in on])-statistics.median([b['wmake'] for b in off]))
    dc=statistics.median([b['cpf'] for b in on])-statistics.median([b['cpf'] for b in off])
    print('delta (ON-OFF): wmake %+.3f ms   cpf %+.3f ms/frame'%(dm,dc/100000.0))
