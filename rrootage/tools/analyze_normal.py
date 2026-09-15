"""Summarize normal interactive telemetry, preserving transition slow frames."""
import argparse
import json
import math
from pathlib import Path
import re
import statistics

ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('log');ap.add_argument('--out')
a=ap.parse_args();raw=Path(a.log).read_bytes()
text=raw.decode('utf-16' if raw.startswith(b'\xff\xfe') else 'utf-8',errors='replace')
text=text.replace('\r\n','\n').replace('\r','\n')
text=text.split('---- uart tail')[0]
# Host input-test annotations can interrupt an arbitrary UART read chunk, even
# inside a decimal number. Remove their exact inserted newlines, not board data.
text=re.sub(r'\n\[input-test\][^\n]*\n','',text)
text=text.rstrip()
frames=[];windows=[];scenes=[];sections=[];discarded_final_window=0
for line in text.splitlines():
    if line.startswith('[rr] frames_us '):
        numbers=list(map(int,line.split()[2:]));n=numbers.pop(0)
        if len(numbers)!=n:
            if line!=text.splitlines()[-1]: raise RuntimeError('truncated non-final frame samples')
            discarded_final_window=n
            windows.pop();scenes.pop()
            continue
        frames.extend(numbers)
    elif line.startswith('[rr] tick '):
        fields=dict(re.findall(r'(tick|nf|tps|st|lives|blt|cmds|bbox|cycles|upd|build|sub|pres|wait|uf|fr|fps|logdrop) (\d+)',line))
        windows.append({k:int(v) for k,v in fields.items()})
    elif line.startswith('[rr] scene '):
        scenes.append({k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)})
    elif line.startswith('[rr]  sec us:'):
        sections.append({k:int(v) for k,v in re.findall(r'(bg|boss|laser|frag|ship|bullet|hud) (\d+)',line)})
if not frames or len(windows)<2: raise RuntimeError('insufficient normal-game telemetry')
samples=sorted(frames)
elapsed=(windows[-1]['fr']-windows[0]['fr'])*.0168
errors=re.findall(r'\[rr\].*(?:engine error|STUCK|present retry).*',text)
result={'frames_sampled':len(frames),'scan_elapsed_seconds':round(elapsed,3),
        'discarded_incomplete_final_window':discarded_final_window,
        'render_cadence_fps':round((len(frames)-1)/elapsed,2),
        'frame_work_mean_ms':round(statistics.mean(samples)/1000,3),
        'frame_work_p95_ms':samples[math.ceil(.95*len(samples))-1]/1000,
        'frame_work_max_ms':max(samples)/1000,
        'frames_over_33ms':sum(t>33333 for t in samples),
        'frames_over_100ms':sum(t>100000 for t in samples),
        'max_update_ms':max(w.get('upd',0) for w in windows)/1000,
        'max_command_build_ms':max(w.get('build',0) for w in windows)/1000,
        'max_underflows':max(w.get('uf',0) for w in windows),
        'max_logdrop':max(w.get('logdrop',0) for w in windows),
        'max_ownership_errors':max(s.get('ownership',0) for s in scenes),
        'scene_states':sorted({(s.get('stage'),s.get('mode'),s.get('boss')) for s in scenes}),
        'game_shell_states':sorted({w.get('st') for w in windows}),
        'logged_errors':errors,
        'section_mean_us':{k:round(statistics.mean(v[k] for v in sections),1) for k in sections[0]} if sections else {},
        'slowest_window_records':sorted(windows,key=lambda w:w.get('upd',0)+w.get('build',0)+w.get('sub',0),reverse=True)[:5]}
print(json.dumps(result,ensure_ascii=False,indent=2))
if a.out: Path(a.out).write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
if elapsed<300 or result['max_underflows'] or result['max_ownership_errors'] or errors or result['max_logdrop']:
    raise SystemExit('Normal-game verification incomplete or failed')
