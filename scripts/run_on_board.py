"""JTAG-program the HDMI demo, observe UART, and leave the animation running.

Run with Efinity Python after bin/setup.bat, with EFINITY_HOME pointing at the
Efinity install root. Does not write Flash or halt CPU.
"""
import argparse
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
parser.add_argument('--port',default='COM11')
parser.add_argument('--seconds',type=float,default=10)
args=parser.parse_args()
logdir=root/'logs'/time.strftime('board_%Y%m%d_%H%M%S')
logdir.mkdir(parents=True)
bit=root/'outflow/riscv_hdmi.bit'
for source in [root/'firmware/build/blit.bin',*list((root/'rtl').rglob('*.v')),*list((root/'ip/soc').glob('*.bin'))]:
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
with serial.Serial(args.port,115200,timeout=0.2) as port:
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
            if b'FAIL=' in b''.join(chunks): break
            time.sleep(0.1)
    finally:
        stop.set();worker.join()
uart=b''.join(chunks).decode('ascii',errors='replace').replace('\r','')
(logdir/'uart.log').write_text(uart,encoding='utf-8')
frames=[int(v,16) for v in re.findall(r'PRESENT frame=([0-9a-f]{8})',uart)]
underflow=[int(v,16) for v in re.findall(r'UNDERFLOW lines=([0-9a-f]{8})',uart)]
errors=[int(v,16) for v in re.findall(r'AXI errors=([0-9a-f]{8})',uart)]
ok=len(frames)>=2 and frames[-1]>frames[0] and underflow and errors and not any(underflow+errors) and 'FAIL=' not in uart
status='PASS' if ok else 'FAIL'
summary=f'{status}: CPU copy verification and live scanout counters; physical HDMI display requires observation.\n'
(logdir/'result.txt').write_text(summary,encoding='utf-8')
(root/'logs/latest_run.txt').write_text(str(logdir)+'\n'+summary,encoding='utf-8')
print(summary+str(logdir),flush=True)
if not ok: raise RuntimeError('Board run did not pass; see UART log')
