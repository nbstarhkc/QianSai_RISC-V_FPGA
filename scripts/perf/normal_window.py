"""Real NORMAL highlighted stage 18: same fixed stage seed, no fire/motion input."""
from pathlib import Path
import sys, re, json, time
ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts'))
from test_all_games_board import Board
name=sys.argv[1] if len(sys.argv)>1 else 'normal_live_baseline'
runs=int(sys.argv[2]) if len(sys.argv)>2 else 3
result=[]
for run in range(runs):
    out=ROOT/'logs'/(name+'_'+str(run))
    b=Board('COM11',out.with_suffix('.uart.log'))
    try:
        b.pad(0); b.read(.3); b.send(b'q'); b.read(.7)
        b.send(b'5'); b.wait('[rr] ready',30)
        for _ in range(4): b.tap('s')
        for _ in range(2): b.tap('d')
        b.tap('f'); start=time.monotonic(); text=b.read(22)
        elapsed=time.monotonic()-start
        b.exit('rrootage')
    finally: b.close()
    text=text.replace('\\n','\n')
    rows=[]
    for block in re.split(r'(?=RR frame=)',text):
        if not block.startswith('RR frame='): continue
        def kv(line): return {k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',line)}
        row=kv(block.splitlines()[0])
        for label,prefix in [('loop','RRL '),('sections','RRP us/frame '),('worst','RRPX '),('cpu','RRCPU bml='),('reuse','RRCPU reuse=')]:
            lines=[l for l in block.splitlines() if l.startswith(prefix)]
            if lines: row[label]=kv(lines[0])
        if row.get('status')==1 and row.get('stage')==18: rows.append(row)
    align={}
    for line in text.splitlines():
        if line.startswith('RRALIGN '): align={k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',line)}
        elif line.startswith('RR frame='):
            f=re.search(r'frame=(\d+)',line)
            if f and align:
                for row in rows:
                    if row['frame']==int(f[1]): row['align']=align.copy()
    result.append(dict(run=run,wall_s=elapsed,rows=rows))
    hot=[r for r in rows if r.get('bullets',0)>=850]
    print(name,run,'hot',[(r['logic'],r['bullets'],r.get('loop',{}).get('total'),r.get('worst',{}).get('total')) for r in hot], 'max',max((r.get('worst',{}).get('total',0) for r in rows),default=0),flush=True)
(ROOT/'logs'/(name+'.json')).write_text(json.dumps(result,indent=2),encoding='utf-8')
