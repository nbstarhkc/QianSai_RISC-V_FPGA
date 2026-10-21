# Drive the board over UART: hub -> rRootage -> PERF, then sweep sizes and log
# RRE telemetry. No human input needed (keys are injected on COM).
import serial, time, sys

PORT = sys.argv[1] if len(sys.argv) > 1 else 'COM11'
LOG = sys.argv[2] if len(sys.argv) > 2 else 'tmp/auto_elem.log'

s = serial.Serial(PORT, 230400, timeout=0.1)
out = open(LOG, 'w', encoding='utf-8', errors='replace')

def pump(sec):
    t = time.time()
    buf = b''
    while time.time() - t < sec:
        buf += s.read(8192)
    text = buf.decode('ascii', 'replace')
    out.write(text); out.flush()
    return text

def key(b, wait=0.35):
    s.write(b)
    time.sleep(wait)

key(b'q', 1.0)          # back to the hub
key(b'5', 0.8)          # 5th tile = rRootage
ready = pump(22)
print('rrootage ready:', '[rr] ready' in ready)
for _ in range(4):      # title: cycle mode 0 -> 4 (PERF)
    key(b'k')
key(b'f', 1.0)          # confirm/start
pump(4)
key(b'v')               # pattern 0 -> 1 (spiral)
print('size16'); pump(26)
key(b'['); print('size14'); pump(26)
key(b'['); print('size12'); pump(26)
key(b'['); print('size10'); pump(26)
key(b'['); print('size8');  pump(26)
out.close()
print('done', LOG)
