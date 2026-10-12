#!/usr/bin/env python3
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
p = ROOT / 'stream/scripts/build_firmware_soa.py'
t = p.read_text()
old = "game_center_sources.append((rr+'/rr_port.c', [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))"
new = "game_center_sources.append((str(__import__('pathlib').Path(r'%s')/'stream'/'firmware'/'rr_port_soa.c'), [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))" % str(ROOT).replace('\\', '/')
if old not in t:
    # maybe already patched
    print('rr_port line state:', 'rr_port_soa' in t)
else:
    t = t.replace(old, new, 1)
    p.write_text(t)
    print('patched rr_port -> rr_port_soa')
print(Path(p).read_text()[Path(p).read_text().find('rr_port'):Path(p).read_text().find('rr_port')+200])
