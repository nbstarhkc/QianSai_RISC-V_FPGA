"""Collect the board's full-screen black/solid-fill 60-frame benchmark."""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path
import re
import time

import serial

ROOT=Path(__file__).resolve().parent.parent
FIELD=re.compile(r'(\w+)=([0-9a-f]{8})')

def parse(text):
    rows=[]
    # UART reads can end anywhere, including in the middle of a hex field.
    for line in text.replace('\r','').split('\n')[:-1]:
        if not line.startswith('SOLID ') or line.startswith(('SOLID begin','SOLID end')):
            continue
        row={k:int(v,16) for k,v in FIELD.findall(line)}
        row['kind']=line.split()[1]
        if row['kind'] in ('audit','selected'):
            if not all(k in row for k in ['size','n','bad']):continue
        elif not all(k in row for k in ['size','n','sw','repeat','frames','elapsed_hi','elapsed_lo',
                                      'work','peak','eng','miss','cmds','hash_begin','hash_end','uf','axi']):
            continue
        if 'elapsed_lo' in row:
            elapsed=(row['elapsed_hi']<<32)+row['elapsed_lo']
            row.update(elapsed_seconds=elapsed/1e8,fps=60e8/elapsed,
                       work_ms=row['work']/1e5,engine_ms=row['eng']/1e5,
                       pass_60fps=(row['miss']==0 and row['work']<=1666667 and row['uf']==row['axi']==0))
        rows.append(row)
    return rows

def summarize(rows):
    result=[]
    for size in [1,2,4,8,16]:
        selected=[r for r in rows if r['size']==size]
        final,=[r for r in selected if r['kind']=='selected']
        chosen=[r for r in selected if r['n']==final['n']]
        hardware=[r for r in chosen if r['kind']=='hardware'][-1]
        cpu=[r for r in chosen if r['kind']=='cpu'][-1]
        after=[r for r in chosen if r['kind']=='hardware_after'][-1]
        audit=[r for r in chosen if r['kind']=='audit'][-1]
        assert hardware['n']==cpu['n']==after['n']==audit['n'] and audit['bad']==0
        assert hardware['pass_60fps'] and after['pass_60fps']
        assert hardware['cmds']==after['cmds']==hardware['n']+1
        assert cpu['cmds']==cpu['eng']==cpu['uf']==cpu['axi']==0
        assert len({r['hash_begin'] for r in [hardware,cpu,after]})==1
        assert len({r['hash_end'] for r in [hardware,cpu,after]})==1
        probes=[r for r in selected if r['kind']=='probe']
        boundary=[r for r in probes if r['n']==hardware['n']]
        adjacent=[r for r in probes if r['n']==hardware['n']+1]
        result.append({'size':size,'max_n':hardware['n'],'hardware':hardware,'cpu':cpu,
                       'hardware_after':after,'audit_bad_pixels':audit['bad'],
                       'boundary_passes':sum(r['pass_60fps'] for r in boundary),
                       'boundary_failures':sum(not r['pass_60fps'] for r in boundary),
                       'adjacent_passes':sum(r['pass_60fps'] for r in adjacent),
                       'adjacent_failures':sum(not r['pass_60fps'] for r in adjacent),
                       'wall_time_ratio':cpu['elapsed_seconds']/hardware['elapsed_seconds'],
                       'work_time_ratio':cpu['work']/hardware['work']})
    return result

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path,required=True)
    ap.add_argument('--port',default='COM22')
    ap.add_argument('--analyze-only',action='store_true')
    ap.add_argument('--resume',action='store_true',help='Continue collecting an already running board test')
    args=ap.parse_args();args.out.mkdir(parents=True,exist_ok=True)
    log=args.out/'uart.log'
    if args.analyze_only:
        text=log.read_text(encoding='utf-8')
    else:
        text=log.read_text(encoding='utf-8') if args.resume else ''
        printed=len(parse(text))
        with serial.Serial(args.port,230400,timeout=.2) as port,log.open('a' if args.resume else 'w',encoding='utf-8',newline='\n') as f:
            if not args.resume:port.reset_input_buffer();port.write(b'8');port.flush()
            deadline=time.monotonic()+1200
            while time.monotonic()<deadline:
                data=port.read(32768).decode('ascii',errors='replace')
                if data:text+=data;f.write(data);f.flush()
                rows=parse(text)
                for row in rows[printed:]:print(json.dumps(row),flush=True)
                printed=len(rows)
                if 'FAIL=' in text:raise RuntimeError(text[-1800:])
                if 'SOLID end' in text and 'GC hold' in text:break
            else:raise RuntimeError('Solid benchmark timed out: '+text[-1800:])
    rows=parse(text);summary=summarize(rows)
    assert (ROOT/'firmware/build/blit.bin').read_bytes()==(ROOT/'logs/ddr_readback.bin').read_bytes()
    result={'captured_at':datetime.now().astimezone().isoformat(),
            'display':[640,480],'background':'ff000000','bullet_color':'ff40e0ff',
            'primitive':'opaque FILL square; one clear plus N fills per hardware frame',
            'moving':True,'seed':'71342ab9','warmup_frames':10,'measured_presented_frames':60,
            'nominal_cpu_hz':100000000,'hud_in_timed_window':False,
            'same_per_frame_motion_replay':True,'application_readback_matches':True,
            'application_sha256':hashlib.sha256((ROOT/'firmware/build/blit.bin').read_bytes()).hexdigest(),
            'summary':summary,'all_raw_records':rows}
    (args.out/'results.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(summary,ensure_ascii=False,indent=2),flush=True)

if __name__=='__main__':main()
