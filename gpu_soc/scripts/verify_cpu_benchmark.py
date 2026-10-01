"""Run the explicit M CPU diagnostic, preserve UART and compare identical work.
The board simulates 3600 game ticks, then returns to its main menu. No image or
Flash writes. Run alone on COM22 after loading the matching firmware.
"""
import argparse
import json
import re
import time
from pathlib import Path
import serial


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--baseline', type=Path)
    args = ap.parse_args()
    raw = bytearray()
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with serial.Serial('COM22', 230400, timeout=.2) as port, args.out.open('wb') as log:
        port.reset_input_buffer()
        port.write(b'M')
        start = time.monotonic()
        while time.monotonic() - start < 90:
            chunk = port.read(4096)
            raw.extend(chunk)
            log.write(chunk)
            if b'BENCH end' in raw:
                break
    text = raw.decode('ascii', errors='replace')
    match = re.search(r'BENCH begin\s+(.*?)BENCH end', text, re.S)
    if not match or 'FAIL=' in text:
        raise RuntimeError('Incomplete/failed CPU benchmark; inspect ' + str(args.out))
    record = {k: int(v, 16) for k, v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})', match[1])}
    if record.get('ticks') != 3600:
        raise RuntimeError('Unexpected simulation length')
    result = {'log': str(args.out), **record,
              'ms_per_tick': record['cycles'] / record['ticks'] / 100000,
              'stage_ms_per_tick': {f'c{i}': record[f'c{i}'] / record['ticks'] / 100000 for i in range(8)}}
    if args.baseline:
        before = json.loads(args.baseline.read_text())
        if (before['ticks'], before['calls'], before['state_hash']) != (record['ticks'], record['calls'], record['state_hash']):
            raise RuntimeError('Simulation differs from baseline; do not claim a speedup')
        result['cycle_reduction_percent'] = (1 - record['cycles'] / before['cycles']) * 100
    args.out.with_suffix('.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
