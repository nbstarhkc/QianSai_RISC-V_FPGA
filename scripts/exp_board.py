"""exp_board — mini latency-probe branch board test.

Flow:
  1. JTAG: halt, load exp_fw.bin @0x800000, resume (fresh bit -> cold caches,
     no trampoline needed).
  2. UART: collect the [LAT] lines (CPU-side latency spectrum printed by
     exp_fw itself — no probe-timing artifacts).
  3. JTAG: set probe_gen mode (APB 0xF8100100: 1 sparse / 2 burst), read the
     mux pure-round-trip accumulators (PER1 0x94/0x98/0x9C) twice, diff.
  4. Repeat read-mux depth 4 and 8 (PER1 0xF0) for a depth cross-check.
"""
import re
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts'))
from jtag_reload import execute

OUT = ROOT / 'logs' / 'exp_mini'
PER1 = 0xF8100200
PROBE = 0xF8100100


def jtag(script, name, expect=None, tries=4):
    """Run an OpenOCD script with retry. The adapter layer intermittently
    fails with 'error during select' — sometimes at startup (killing the whole
    script), sometimes at shutdown (harmless). A required echo proves the
    script really ran; otherwise retry."""
    log = OUT / (name + '.log')
    for attempt in range(tries):
        try:
            execute(script, str(log))
        except RuntimeError:
            pass
        text = log.read_text(errors='replace')
        if expect is None or expect in text:
            return text
        print('[retry] %s attempt %d: expected %r not found' % (name, attempt + 1, expect), flush=True)
        time.sleep(1.0)
    raise SystemExit('jtag %s failed after %d tries' % (name, tries))


def jtag_vals(script, name, tags):
    text = jtag(script, name)
    out = {}
    for t in tags:
        m = re.search(t + r'=(\S+)', text)
        out[t] = int(m.group(1), 16) if m else None
    return out


def load_fw():
    print('[load] halting and loading exp_fw ...', flush=True)
    bin_path = str((ROOT / 'firmware/build/exp_fw.bin').as_posix())
    script = ('load_image {' + bin_path + '} 0x00F9002000 bin' + chr(10)
              + 'reg pc 0xF9002000' + chr(10)
              + 'resume' + chr(10)
              + 'echo "CFGLOADED"' + chr(10))
    jtag(script, 'load', expect='CFGLOADED')
    time.sleep(3.0)


def read_lat(tag):
    v = jtag_vals(('set s [lindex [read_memory 0x%08x 32 1] 0]\n'
                   'set n [lindex [read_memory 0x%08x 32 1] 0]\n'
                   'set x [lindex [read_memory 0x%08x 32 1] 0]\n'
                   'echo "SUM=$s N=$n MAX=$x"\nresume\n'
                   % (PER1 + 0x94, PER1 + 0x98, PER1 + 0x9C)), 'lat_' + tag,
                  ['SUM', 'N', 'MAX'])
    return v


def set_mode(mode):
    jtag('write_memory 0x%08x 32 {%d}\nresume\n' % (PROBE, mode), 'mode_%d' % mode)


def set_depth(depth):
    jtag('write_memory 0x%08x 32 {%d}\nresume\n' % (PER1 + 0xF0, depth), 'depth_%d' % depth)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    load_fw()
    time.sleep(8.0)
    import serial
    port = serial.Serial(sys.argv[1] if len(sys.argv) > 1 else 'COM22', 230400, timeout=0.2)
    text = ''
    t0 = time.monotonic()
    while time.monotonic() - t0 < 30 and '[EXP] CPU-side done' not in text:
        text += port.read(16384).decode('ascii', errors='replace')
    for line in text.splitlines():
        if line.startswith('[LAT]') or line.startswith('[EXP]'):
            print(line, flush=True)
    (OUT / 'cpu_lat.txt').write_text(text, encoding='utf-8')
    port.close()

    results = []
    for depth in (4, 8):
        set_depth(depth)
        for mode, mname in ((1, 'sparse'), (2, 'burst')):
            set_mode(mode)
            a = read_lat('d%d_m%d_a' % (depth, mode))
            time.sleep(0.5 if mode == 2 else 10.0)
            b = read_lat('d%d_m%d_b' % (depth, mode))
            wall = (b['SUM'] - a['SUM']) & 0xFFFFFFFF
            n = (b['N'] - a['N']) & 0xFFFFFFFF
            row = {'depth': depth, 'mode': mname, 'sum': wall, 'n': n,
                   'avg_beats': (wall / n) if n else 0}
            print('[d%d %s] samples=%d avg_round_trip=%.1f beats (%.2f us)' % (
                depth, mname, n, row['avg_beats'], row['avg_beats']/100.0), flush=True)
            results.append(row)
    set_mode(0)
    (OUT / 'probe.json').write_text(
        __import__('json').dumps(results, indent=2) + '\n', encoding='utf-8')
    print('[exp_board] wrote', OUT / 'probe.json', flush=True)


if __name__ == '__main__':
    main()
