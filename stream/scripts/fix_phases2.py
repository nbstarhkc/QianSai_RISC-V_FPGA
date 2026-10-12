#!/usr/bin/env python3
from pathlib import Path
import re
p = Path(__file__).resolve().parent.parent / "rtl/sprite_batch.v"
t = p.read_text()
# map existing unique labels in order to 0,1,2,3,4,5,6,7
labs = re.findall(r"4'd([0-9]):", t)
print("labels", labs)
uniq = []
for x in labs:
    if x not in uniq:
        uniq.append(x)
m = {old: str(i) for i, old in enumerate(uniq)}
print("map", m)
def repl(mo):
    return "4'd" + m[mo.group(1)] + ":"
# only replace case labels of form 4'dN:
t2 = re.sub(r"4'd([0-9]):", repl, t)
# also phase <= 4'dN should use new numbers - they're already sequential-ish
p.write_text(t2)
print("done", re.findall(r"4'd([0-9]):", t2))
