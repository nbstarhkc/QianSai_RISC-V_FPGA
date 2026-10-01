"""Compare game ticks with display time during uninterrupted RUN intervals.

Use capture-free logs from verify_kit_board.py. Adjacent RUN reports exclude
reward/pause transitions; scanout remains 60 Hz even when drawing is slower.
"""
import argparse
import json
import re
from pathlib import Path


def analyze(path):
    records=[]
    for block in path.read_text(encoding='utf-8').split('HW fps=')[1:]:
        record={k:int(v,16) for k,v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})','fps='+block)}
        if 'cpu' in record and 'logic_ticks' in record:
            records.append(record)
    if any(r.get('underflow') or r.get('axi_errors') for r in records):
        raise ValueError('Video/AXI error in observation')
    intervals=[(a,b) for a,b in zip(records[1:],records[2:])
               if a['scene']==b['scene']==4 and b['game_frame']>a['game_frame']]
    if len(intervals)<4:
        raise ValueError('Need at least four uninterrupted RUN intervals')
    scans=sum(b['sc_delta'] for a,b in intervals)
    ticks=sum(b['game_frame']-a['game_frame'] for a,b in intervals)
    return {'log':str(path),'reports':len(records),'run_intervals':len(intervals),
            'wall_seconds':scans/60,'game_seconds':ticks/60,
            'logic_hz':ticks*60/scans,'render_fps':3600*len(intervals)/scans,
            'clamped_render_frames':sum(b['logic_clamps'] for a,b in intervals),
            'underflow':0,'axi_errors':0,
            'limits':'Adjacent RUN endpoints only; captures excluded by the recording procedure. '
                     'Logic/render endpoint skew can differ by a few ticks.'}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--out',type=Path)
    args=parser.parse_args()
    result=json.dumps(analyze(args.log),indent=2)+'\n'
    if args.out:args.out.write_text(result,encoding='utf-8')
    print(result,end='')
