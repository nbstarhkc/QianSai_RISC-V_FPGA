import re, sys, statistics
p = sys.argv[1] if len(sys.argv)>1 else 'logs/dev_uart.log'
txt = open(p, encoding='utf-8', errors='replace').read()
# split into per-report blocks starting at HW fps=
blocks = re.findall(r'HW fps=([0-9a-f]{8})(.*?)(?=HW fps=|$)', txt, re.S)
def g(body, pat):
    m = re.search(pat, body); return int(m.group(1),16) if m else None
rows=[]
for fps, body in blocks:
    rows.append(dict(fps=int(fps,16),
                     rdp2=g(body,r'rdp2=([0-9a-f]{8})'),
                     bgp =g(body,r'bg_pipe=([0-9a-f]{8})'),
                     nen =g(body,r'\n\s*enemies=([0-9a-f]{8})') or g(body,r'enemies=([0-9a-f]{8})'),
                     cap =g(body,r'cap=([0-9a-f]{8})'),
                     p03 =g(body,r'p03=([0-9a-f]{8})'),
                     p0a =g(body,r'p0a=([0-9a-f]{8})'),
                     p08 =g(body,r'p08=([0-9a-f]{8})'),
                     p15 =g(body,r'p15=([0-9a-f]{8})')))
print(f'total report blocks: {len(rows)}')
for st in (1,0):
    sel=[r for r in rows if r['rdp2']==st and (r['nen'] is None or r['nen']>=370)]
    fps=[r['fps'] for r in sel]
    if not fps:
        print(f'rdp2={st}: no steady samples (nen>=370)'); continue
    def med(k):
        v=[r[k] for r in sel if r[k] is not None]
        return int(statistics.median(v)) if v else 0
    print(f'rdp2={st}: n={len(fps)} fps med={int(statistics.median(fps))} min={min(fps)} max={max(fps)} '
          f'| p03 med={med("p03")} p0a med={med("p0a")} p08 med={med("p08")} p15 med={med("p15")}')
# chronological compact view
print('--- chronology (idx fps rdp2 nen) ---')
for i,r in enumerate(rows):
    print(i, r['fps'], r['rdp2'], r['nen'])
