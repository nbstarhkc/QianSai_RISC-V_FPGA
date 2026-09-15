"""Serial board A/B sweep with the identical background-audit application."""
from pathlib import Path
import subprocess
import sys
from check_bg_audit import check
ROOT=Path(__file__).resolve().parents[1]
cases=[('mux32_off_moving','mux2_128.bit','0,32,1'),
       ('single128_moving','sync_bram128.bit','7,128,1'),
       ('mux128_static','mux2_128.bit','7,128,0'),
       ('mux128_no_prefetch','mux2_128.bit','3,128,1')]
for name,bit,config in cases:
    log=ROOT/'logs/perf_20260915'/('bg_'+name+'.txt')
    print('START',name,flush=True)
    with log.open('w',encoding='utf-8') as out:
        subprocess.run([sys.executable,'-u','tools/deploy_app.py','firmware/build/bg_audit.bin',
            '--bit','logs/perf_20260914/'+bit,'--bg-audit',config,'--secs','25'],
            cwd=ROOT,stdout=out,stderr=subprocess.STDOUT,check=True)
    check(log)
    print('PASS',name,flush=True)
