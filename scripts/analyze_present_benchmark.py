"""Compare blocking presentation and triple buffering in the same frozen scene.
Run dev.py --attach --observe 72 --keys '0:B,24:J,48:J' on BUF3 hardware.
Preserves raw logs and excludes the first mixed report after each mode switch.
"""
import argparse
import json
import re
import statistics
from pathlib import Path

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('log', type=Path)
ap.add_argument('--out', type=Path, required=True)
args = ap.parse_args()
groups = {0: [], 1: []}
previous = None
excluded = 0
for block in args.log.read_text(encoding='utf8').split('HW fps=')[1:]:
    sample = {k: int(v, 16) for k, v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})', 'fps='+block)}
    if 'cpu' not in sample or 'triple_buffer' not in sample:
        continue
    if sample.get('underflow') or sample.get('axi_errors'):
        raise SystemExit('Video/AXI error in benchmark')
    mode = sample['triple_buffer']
    if mode != previous:
        previous = mode
        excluded += 1
        continue
    if sample.get('game_frame') != 10000 or sample.get('enemies') != 384 or sample.get('affine_uncached'):
        raise SystemExit('Expected frozen 384 enemies with texture cache enabled')
    groups[mode].append(sample)
result = {'log': str(args.log), 'excluded_transition_reports': excluded, 'groups': {}}
for mode, samples in groups.items():
    if len(samples) < 4:
        raise SystemExit('Too few stable reports for mode '+str(mode))
    record = {'reports': len(samples), 'fps': 3600*len(samples)/sum(s['sc_delta'] for s in samples),
              'dropped_vsyncs': sum(s['fdrop'] for s in samples)}
    for key in ('peak', 'eng', 'sim_ticks', 'world_ticks', 'hud_ticks', 'wait_ticks', 'trail_ticks'):
        record[key] = round(statistics.mean(s[key] for s in samples), 1)
    result['groups']['triple' if mode else 'blocking'] = record
result['fps_gain_percent'] = 100*(result['groups']['triple']['fps']/result['groups']['blocking']['fps']-1)
args.out.write_text(json.dumps(result, indent=2)+'\n', encoding='utf8')
print(json.dumps(result, indent=2))
