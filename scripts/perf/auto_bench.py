# Drive the PERF element scene over UART and run the +50-step bench for each size.
import serial, time, sys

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
