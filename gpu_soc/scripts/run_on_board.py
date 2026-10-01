"""JTAG-program the HDMI demo, observe UART, and leave the animation running.

Run with Efinity Python after bin/setup.bat, with EFINITY_HOME pointing at the
Efinity install root. Does not write Flash or halt CPU.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import threading
import time

efinity_home=os.environ.get('EFINITY_HOME')
if not efinity_home: raise SystemExit('EFINITY_HOME is not set; point it at your Efinity install root')

import serial

root=Path(__file__).resolve().parent.parent
os.chdir(root)
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port',default='COM22')
parser.add_argument('--baud',type=int,default=230400)
parser.add_argument('--seconds',type=float,default=10)
parser.add_argument('--expected-revision',type=lambda value:int(value,0),default=None)
args=parser.parse_args()
logdir=root/'logs'/time.strftime('board_%Y%m%d_%H%M%S')
logdir.mkdir(parents=True)
bit=root/'outflow/riscv_hdmi.bit'
image_record={'bit':str(bit),'sha256':hashlib.sha256(bit.read_bytes()).hexdigest(),
              'bytes':bit.stat().st_size,'expected_revision':args.expected_revision}
(logdir/'image.json').write_text(json.dumps(image_record,indent=2)+'\n',encoding='utf-8')
# The independently downloaded DDR application is not embedded in the bitstream.
for source in [*list((root/'firmware/boot').glob('*.c')),*list((root/'firmware/boot').glob('*.S')),*list((root/'rtl').rglob('*.v')),*list((root/'ip/soc').glob('*.bin'))]:
    if source.stat().st_mtime>bit.stat().st_mtime:
        raise RuntimeError('FPGA image is older than input: '+str(source))
def run(command,name):
    result=subprocess.run(command,capture_output=True,text=True,errors='replace',timeout=90)
    out=result.stdout+result.stderr
    (logdir/name).write_text(out,encoding='utf-8')
    print(out,flush=True)
    if result.returncode: raise RuntimeError(name+' failed')
    return out
pgm=os.path.normpath(str(Path(efinity_home)/'pgm'/'bin'/'ftdi_pgm.bat'))
targets=run(['cmd','/d','/c',pgm,'--list_usb'],'usb.log')
urls=re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)',targets)
if len(urls)!=1: raise RuntimeError('Expected one FT4232H channel B')
stop=threading.Event()
chunks=[]
with serial.Serial(args.port,args.baud,timeout=0.2) as port:
    def capture():
        while not stop.is_set():
            data=port.read(1024)
            if data:
                chunks.append(data)
                print(data.decode('ascii',errors='replace'),end='',flush=True)
    worker=threading.Thread(target=capture)
    worker.start()
    try:
        out=run(['cmd','/d','/c',pgm,str(bit),'-m','jtag','--url',urls[0],
            '--board_profile','Generic Board Profile Using FT4232H','--jtag_clock_freq','6000000'],'jtag.log')
        if 'finished with JTAG programming' not in out: raise RuntimeError('JTAG success not confirmed')
        deadline=time.monotonic()+args.seconds
        while time.monotonic()<deadline:
            current=b''.join(chunks)
            if b'FLASH TO DDR bytes=' in current and b'FAIL=' in current.rsplit(b'FLASH TO DDR bytes=',1)[-1]: break
            time.sleep(0.1)
    finally:
        stop.set();worker.join()
uart=b''.join(chunks).decode('ascii',errors='replace').replace('\r','')
(logdir/'uart.log').write_text(uart,encoding='utf-8')
if args.expected_revision is not None:
    from jtag_reload import execute
    check='''
set check_status [catch {
 set revision [lindex [read_memory 0xf810020c 32 1] 0]
 echo "FPGA_REVISION=$revision"
 if {$revision != %d} {error "Hardware revision does not match the programmed image"}
} check_error]
resume
if {$check_status} {error $check_error}
shutdown
''' % args.expected_revision
    print(execute(check,logdir/'revision.log'),flush=True)
# The firmware's phase report was renamed during the modularisation; match the
# lines it actually prints now (see firmware/main.c's report() calls). Require
# several clean phases so a single good sample cannot mask a later underflow.
# UART capture starts before configuration and can contain reports from the old
# image. Keep them in uart.log, but validate only the new Flash startup epoch.
boot_at=uart.rfind('FLASH TO DDR bytes=')
boot=uart[boot_at:] if boot_at>=0 else ''
fps=[int(v,16) for v in re.findall(r'HW fps=([0-9a-f]{8})',boot)]
underflow=[int(v,16) for v in re.findall(r'underflow=([0-9a-f]{8})',boot)]
errors=[int(v,16) for v in re.findall(r'axi_errors=([0-9a-f]{8})',boot)]
alive=[int(v,16) for v in re.findall(r'alive=([0-9a-f]{8})',boot)]
ok=(len(fps)>=2 and underflow and errors and not any(underflow+errors)
    and not any(f==0 for f in fps) and 'FAIL=' not in boot)
status='PASS' if ok else 'FAIL'
extra=('HW fps max=%d, elements max=%d, phases=%d; physical HDMI display requires observation.'
       % (max(fps) if fps else 0, max(alive) if alive else 0, len(fps)))
summary=f'{status}: live scanout counters (underflow/axi_errors), frame rate and population. {extra}\n'
(logdir/'result.txt').write_text(summary,encoding='utf-8')
(root/'logs/latest_run.txt').write_text(str(logdir)+'\n'+summary,encoding='utf-8')
print(summary+str(logdir),flush=True)
if not ok: raise RuntimeError('Board run did not pass; see UART log')
