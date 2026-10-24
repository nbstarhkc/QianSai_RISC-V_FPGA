# Drive the PERF element scene over UART and run the +50-step bench for each size.
# --fixed uses the PERF-only '=' target key (1000), never the calibration ramp.
import serial, time, sys
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'scripts'))
from test_all_games_board import Board

if '--fixed' in sys.argv:
    name = sys.argv[sys.argv.index('--fixed')+1]
    board = Board('COM11', ROOT/'logs'/(name+'.uart.log'))
    try:
        board.pad(0); board.send(b'q'); board.read(.7)
        board.send(b'5'); board.wait('[rr] ready',30)
        for _ in range(4): board.tap('k')
        board.tap('f'); board.read(2)
        # UART held protocol has only six bits: Y cannot be injected here.
        # v also runs pushbench, so drain it and discard this transition entirely.
        board.send(b'v'); board.read(8)
        for size in (16,14):
            if size==14: board.tap('[')
            for count in ((1000,1100) if '--plus1100' in sys.argv else (1000,)):
                board.tap('=')
                if count==1100: board.tap('+')
                board.read(4)
                text=board.read(10)
                import re
                assert re.search(r'RRE n='+str(count)+r' target='+str(count)+r' size='+str(size)+r' pat=1 ',text),text[-1000:]
                print('FIXED',name,size,count, '\n'.join(l for l in text.splitlines() if l.startswith(('RRE ','RRL ','RRP us/'))),flush=True)
        board.exit('rrootage')
    finally:
        board.close()
    sys.exit(0)

PORT = sys.argv[1] if len(sys.argv) > 1 else 'COM11'
LOG = sys.argv[2] if len(sys.argv) > 2 else 'tmp/auto_bench.log'

s = serial.Serial(PORT, 230400, timeout=0.1)
out = open(LOG, 'w', encoding='utf-8', errors='replace')

def pump(sec):
    t = time.time(); buf = b''
    while time.time() - t < sec:
        buf += s.read(8192)
    text = buf.decode('ascii', 'replace')
    out.write(text); out.flush()
    return text

def key(b, wait=0.35):
    s.write(b); time.sleep(wait)

key(b'q', 1.0); key(b'5', 0.8)
ready = pump(22)
print('rrootage ready:', '[rr] ready' in ready)
for _ in range(4): key(b'k')       # title: mode 0 -> 4 (PERF)
key(b'f', 1.0); pump(4)
key(b'v')                          # pattern 0 -> 1 (spiral)
first = True
for label in ('16', '14', '12', '10', '8'):
    if not first: key(b'[')        # size down 2 px
    key(b'b')                      # bench: 600 -> 2000, +50 / 60 frames
    print('bench size', label, flush=True)
    pump(34)
    first = False
out.close()
print('done', LOG)
