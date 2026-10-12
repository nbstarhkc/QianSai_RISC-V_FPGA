#!/usr/bin/env python3
from pathlib import Path
import re

p = Path(__file__).resolve().parent.parent / "rtl/sprite_batch.v"
t = p.read_text()
# After matrix split we have two 4'd2 labels. Walk the case and renumber uniquely.
# Strategy: find the always block case(phase) and rewrite labels sequentially for
# each case arm we care about, keeping default.
# Simpler: from the end, shift labels 6->7,5->6,4->5,3->4 for the ones AFTER the
# new 4'd2 matrix inverse arm.

# Find all "4'dN: begin" positions
labs = [(m.start(), m.group()) for m in re.finditer(r"4'd([0-9]):", t)]
print("before:", labs)

# The first 4'd1 is matrix fwd, first 4'd2 after that is matrix inv (new),
# then corners_1, corners_2, clip, map, emit. That's 7 arms + default.
# old labels after insert are wrong. Just replace in order after 'matrix inv'.

# Locate matrix inverse block (phase <= 4'd2 is end of 4'd1)
idx = t.find("phase <= 4'd2;")
# from there, the next labels should be 2,3,4,5,6 but we want 2 already used.
# Rename subsequent unique: any 4'd2 after idx to 4'd3, then 4'd3->4'd4 ... from the end.

tail = t[idx:]
# from the end shift
for old, new in [("4'd6:", "4'd7:"), ("4'd5:", "4'd6:"), ("4'd4:", "4'd5:"), ("4'd3:", "4'd4:"), ("4'd2:", "4'd3:")]:
    # only replace in tail after first occurrence of 4'd2 which is the matrix inv's phase assign
    # do replace_all in tail but skip the first 4'd2 (the phase <= 4'd2)
    pass

# Cleaner: unique-ify by walking
out = []
i = 0
seen2 = False
while i < len(t):
    m = re.match(r"4'd([0-9]):", t[i:])
    if m and i >= idx:
        n = int(m.group(1))
        if n == 2 and not seen2:
            seen2 = True  # matrix inverse arm keep 2
            out.append(t[i:i+len(m.group(0))])
            i += len(m.group(0))
            continue
        if n == 2 and seen2:
            out.append("4'd3:")
            i += len(m.group(0))
            continue
        if n >= 3:
            out.append(f"4'd{n+1}:")
            i += len(m.group(0))
            continue
    out.append(t[i])
    i += 1
t2 = "".join(out)
# also fix phase <= assignments after 4'd1
# phase <= 4'd2 is correct (go to matrix inv)
# matrix inv should go to 3 (corners1)
t2 = t2.replace("phase <= 4'd2;\n        end\n        4'd2:", "phase <= 4'd2;\n        end\n        4'd2:", 1)
# after matrix inv, phase <= 4'd2 currently - should be 4'd3
# find the ia<= block ending
t2 = t2.replace("""          id <= mul16(cs_r, inv_fix);
          phase <= 4'd2;
        end""", """          id <= mul16(cs_r, inv_fix);
          phase <= 4'd3;
        end""", 1)

labs2 = [(m.start(), m.group()) for m in re.finditer(r"4'd([0-9]):", t2)]
print("after:", labs2)
p.write_text(t2)
print("ok")
