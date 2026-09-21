import re, pathlib, statistics, sys
keys=['cpf','sim_ticks','c2','pvec','etot','pcoll','pdmg','pvis','phit','hitcalls','hitcells','hitchecks','logic_clamps','logic_ticks','alive','nen','ncmd','wbody','wshad','world_ticks','copy','load','peak','fdrop','vec']
for name in sys.argv[1:]:
 p=pathlib.Path('logs')/name
 rows=[]; cur={}
 for line in p.read_text(errors='ignore').splitlines():
  m=re.match(r'^([^=\s][^=]*?)=([0-9a-fA-F]+)\s*$',line.strip())
  if m:
   k,v=m.group(1).strip(),int(m.group(2),16)
   if k in keys: cur[k]=v
   if k=='cpu': rows.append(cur);cur={}
 print('\n'+name,'reports',len(rows))
 for r in rows:
  r['_full']=all(k in r for k in ('cpf','sim_ticks','c2'))
 good=[r for r in rows if r.get('_full') and r.get('alive',0)>=700]
 def stat(k): 
  a=[r[k] for r in good if k in r]; return (len(a), statistics.median(a) if a else None, statistics.mean(a) if a else None, min(a) if a else None, max(a) if a else None)
 for k in keys: print(k,stat(k))
