import re, pathlib, json, statistics
for path in ['logs/diag_siege_300c.log','logs/mathaccel_siege_on.log']:
 p=pathlib.Path(path)
 if not p.exists(): continue
 reports=[]; cur={}; keep=['cpf','sim_ticks','world_ticks','hud_ticks','logic_ticks','logic_clamps','c2','pvec','etot','pvis','phit','pcoll','pdmg','pcopy','pprop','hitcalls','hitcells','hitchecks','alive','  enemies','  bullets','  drops','diag_enemy_marker','diag_enemy_render','diag_nen_visible','siege_kills','siege_spawns','siege_refill_off','vec','scene','wbody','wshad','wsort','wproj','enemy','nen','copy','ncp','load','peak','fdrop','scan_banks','sc_delta']
 for line in p.read_text(errors='ignore').splitlines():
  m=re.match(r'^([^=\s][^=]*?)=([0-9a-fA-F]+)\s*$',line.strip())
  if m:
   k=m.group(1).strip();v=int(m.group(2),16)
   if k in keep: cur[k]=v
   if k=='cpu': reports.append(cur);cur={}
 # reports include only full ones if cpu exists
 print('\n',path,'reports',len(reports))
 for r in reports[-8:]:
  print(json.dumps({k:r.get(k) for k in keep},sort_keys=True))
