#!/usr/bin/env python3
from pathlib import Path
p = Path(__file__).resolve().parents[1] / "scripts/gen_top_w2.py"
# actually this file IS in scripts/, so parents[1] is stream, scripts/gen_top
p = Path(__file__).resolve().parent / "gen_top_w2.py"
t = p.read_text()
bad = "'assign apb_prdata=(apb_paddr[15:8]==8'h09) ? sb_prdata : bu_select ? bu_prdata : foe_select ? foe_prdata :',"
good = '''"assign apb_prdata=(apb_paddr[15:8]==8'h09) ? sb_prdata : bu_select ? bu_prdata : foe_select ? foe_prdata :",'''
if bad in t:
    t = t.replace(bad, good, 1)
    p.write_text(t)
    print("fixed quote")
else:
    print("pattern not found")
    for i,l in enumerate(t.splitlines(),1):
        if "sb_prdata" in l and "apb_prdata" in l:
            print(i, repr(l))
print("compile check", end=" ")
import ast
ast.parse(p.read_text())
print("OK")
