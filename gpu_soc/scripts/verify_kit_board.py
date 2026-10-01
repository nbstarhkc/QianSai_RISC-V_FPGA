"""Exercise the running Kit game on the board through the original wave timeline.
Uses test invincibility/autopilot and confirms reward menus; no synthesis or load.
Start with a freshly loaded application at its main menu. Saves every UART byte.
"""
import argparse
import json
import re
import time
from pathlib import Path
import serial


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', default='COM22')
    ap.add_argument('--seconds', type=float, default=1200)
    ap.add_argument('--require-endless', action='store_true', help='fail unless source waves transition into endless survival')
    ap.add_argument('--late-game', action='store_true', help='N diagnostic: level-96 build at eight minutes, test autopilot/invincibility')
    ap.add_argument('--restart', action='store_true', help='restart the current character directly; also exits visual diagnostics')
    ap.add_argument('--out', type=Path, default=None, help='UART log destination')
    args = ap.parse_args()
    root = Path(__file__).resolve().parent.parent
    log = args.out or root/'logs/kit_full_stage_uart.log'
    log.parent.mkdir(parents=True,exist_ok=True)
    samples, pending, reached_endless, last_action = [], '', False, 0.
    discarded_transition = False
    with serial.Serial(args.port, 230400, timeout=.2) as port, log.open('wb') as output:
        port.reset_input_buffer()
        for key in (b'N' if args.late_game else b'RGO' if args.restart else b'FDFFGO'):
            port.write(bytes([key]))
            time.sleep(.18)
        start = time.monotonic()
        while time.monotonic()-start < args.seconds:
            chunk = port.read(4096)
            output.write(chunk)
            pending += chunk.decode('ascii', errors='replace').replace('\r','')
            if 'FAIL=' in pending:
                raise RuntimeError('Board reported FAIL; inspect '+str(log))
            while '\n cpu=' in pending:
                end = pending.find('\n', pending.index('\n cpu=')+1)
                if end < 0:
                    break
                block, pending = pending[:end], pending[end:]
                record = {k:int(v,16) for k,v in re.findall(r'([a-z][a-z0-9_]*)=([0-9a-f]{8})',block)}
                if 'game_frame' not in record or 'fps' not in record:
                    continue
                if record.get('underflow') or record.get('axi_errors'):
                    raise RuntimeError('Board video/AXI error; inspect '+str(log))
                # The first complete 60-frame report may include the preceding
                # gallery/capture. Preserve it in raw UART, exclude from this run.
                if not discarded_transition:
                    discarded_transition = True
                    continue
                samples.append(record)
                if len(samples)%30 == 0:
                    print(f"{time.monotonic()-start:.0f}s: game={record['game_frame']/60:.1f}s "
                          f"scene={record['scene']} enemies={record.get('enemies')} "
                          f"waves={record.get('waves')} pending={record.get('pending')} "
                          f"sc_delta={record.get('sc_delta')}", flush=True)
                if record.get('endless') and record['scene']==4:
                    reached_endless = True
                if reached_endless and args.require_endless:
                    break
                if record['scene'] in (5,6) and time.monotonic()-last_action > .8:
                    port.write(b'F')
                    last_action = time.monotonic()
            if reached_endless and args.require_endless:
                break
        if samples and samples[-1]['scene']==4:
            port.write(b'Q')
    summary = {'reached_endless':reached_endless, 'reports':len(samples), 'excluded_initial_transition_reports':int(discarded_transition), 'last':samples[-1] if samples else {},
               'max_enemies':max((s.get('enemies',0) for s in samples),default=0),
               'max_visible':max((s.get('alive',0) for s in samples),default=0),
               'dropped_vsyncs':sum(s.get('fdrop',0) for s in samples),
               'max_scan_delta':max((s.get('sc_delta',0) for s in samples),default=0)}
    log.with_suffix('.json').write_text(json.dumps(summary,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(summary,indent=2))
    if not samples:
        raise SystemExit('No complete gameplay reports; observation did not verify the board.')
    if args.require_endless and not reached_endless:
        raise SystemExit('Endless phase not reached within the observation limit.')


if __name__ == '__main__':
    main()
