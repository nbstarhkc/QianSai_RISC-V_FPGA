import re,pathlib,statistics,json
keep=['cpu','cpf','sim_ticks','world_ticks','hud_ticks','logic_ticks','logic_clamps','c0','c1','c2','c3','c4','c5','c6','c7','pvec','etot','pvis','phit','pcoll','pdmg','pcopy','pprop','hitcalls','hitcells','hitchecks','alive','enemies','drops','bullets','vec','siege_kills','siege_spawns','siege_refill_off','scene','fdrop','nen','ncp','enemy','copy','load','peak','ncmd','wbody','wshad','wsort','wproj','diag_enemy_marker','diag_enemy_render','diag_nen_visible']
for fn in ['math_siege_ab.log','isqrt_mul_siege.log','mathaccel_siege_on.log','mathaccel_siege_dedup.log','mathaccel_siege_cache.log','mathaccel_siege_damage_cache.log','fix_slots_siege90.log','fix_slots64_siege90.log','enemy_probe_siege50.log','probe_split_siege80.log']:
 p=pathlib.Path('logs')/fn
 if not p.exists(): continue
 reports=[];cur={}; keys=[]
 for line in p.read_text(errors='ignore').splitlines():
  s=line.strip();m=re.match(r'^([A-Za-z_][A-Za-z0-9 _]*)=([0-9a-fA-F]+)$',s)
  if m:
   k=m.group(1).strip();v=int(m.group(2),16)
   if k=='cpu' and cur: reports.append(cur);cur={};keys=[]
   cur[k]=v;keys.append(k)
   if k=='cpu': keys=[]
  elif s=='cpu=0': pass
 if cur: reports.append(cur)
 print('\n###',fn,'reports',len(reports))
 for r in reports[-6:]:
  vals={k:r.get(k) for k in keep if k in r}
  print(json.dumps(vals,sort_keys=True))
