"""轮询直到 g_el_frames 停止增长,立即抓 0x7c 探针现场(冻结根因定位)。"""
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "PROBE=[read_memory 0xf810087c 32 1]"
echo "FESTAT=[read_memory 0xf8100804 32 1]"
echo "FEEMIT=[read_memory 0xf8100834 32 1]"
echo "SLOTB=[read_memory 0xf810083c 32 1]"
echo "BLST=[read_memory 0xf8100004 32 1]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
echo "PC=[reg pc]"
resume
shutdown
'''


def run(tag):
    try:
        out = execute(SCRIPT, ROOT / 'logs' / f'poll_{tag}.log')
    except RuntimeError:
        out = (ROOT / 'logs' / f'poll_{tag}.log').read_text(encoding='utf-8', errors='replace')
    for line in out.splitlines():
        if any(k in line for k in ('PROBE=', 'FESTAT=', 'FEEMIT=', 'SLOTB=', 'BLST=', 'EL=', 'PC=')):
            print(tag, line.strip(), flush=True)
    return out


prev_frames = -1
stable = 0
for i in range(40):
    out = run(str(i))
    frames = None
    for line in out.splitlines():
        if 'EL=[' in line:
            try:
                frames = int(line.split('EL=[')[1].split(' ')[1], 16)
            except Exception:
                pass
    if frames is None:
        print('EL parse failed; retry'); time.sleep(3); continue
    if frames == prev_frames:
        stable += 1
        if stable >= 2:
            print(f'FROZEN at frames={frames}; probe captured above')
            break
    else:
        stable = 0
    prev_frames = frames
    time.sleep(4)
else:
    print('no freeze observed in polling window')
