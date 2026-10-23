"""Compare bounded in-memory frame traces by stage steps and live counts."""
from pathlib import Path
import argparse
import json
import re
import statistics

ROOT = Path(__file__).resolve().parents[2]


def read_rows(path):
    text = path.read_text(encoding='utf-8')
    if 'RREVENT done' not in text:
        raise ValueError('Incomplete event trace: ' + str(path))
    rows = [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', line))
            for line in text.splitlines() if line.startswith('RRE ')]
    if not rows or len(rows) >= 384:
        raise ValueError('Empty or potentially truncated trace: ' + str(path))
    return rows


def key(row):
    return tuple(row[f] for f in ('from', 'to', 'nf0', 'nf', 'steps'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', default='event_base')
    parser.add_argument('--candidate', default='event_xy')
    parser.add_argument('--runs', type=int, default=3)
    parser.add_argument('--out', type=Path, default=ROOT/'logs/event_slice_comparison.json')
    args = parser.parse_args()
    runs = {tag: [read_rows(ROOT/'logs'/f'{prefix}_{i}.uart.log') for i in range(args.runs)]
            for tag, prefix in (('base', args.baseline), ('xy', args.candidate))}
    shared = set.intersection(*[{key(row) for row in rows}
                                for group in runs.values() for rows in group])
    shared = {k for k in shared if k[0] >= 250 and k[1] <= 500 and k[4] == 1}
    if not shared:
        raise ValueError('No matching single-step frames')
    result = {'paired_event_count': len(shared),
              'units': 'ticks at 100MHz; divide by 100000 for ms',
              'limitation': 'Step/live-count matching does not prove full game-state or RNG equivalence.',
              'runs': {}, 'events': {}}
    for tag, group in runs.items():
        result['runs'][tag] = []
        for rows in group:
            subset = [row for row in rows if key(row) in shared]
            result['runs'][tag].append({f: statistics.mean(row[f] for row in subset)/100000
                                       for f in ('logic', 'build', 'drain', 'present', 'end')})
    for step in (378, 390, 402):
        result['events'][step] = {
            tag: [next((row for row in rows if row['to'] == step and row['steps'] == 1), None)
                  for rows in group] for tag, group in runs.items()}
    args.out.write_text(json.dumps(result, indent=2), encoding='utf-8')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
