"""UART equivalents of live-demo controls; capture only in cooperative hold."""
import argparse
import json
import re
import subprocess
import sys
import time
from pathlib import Path
import serial
from jtag_reload import execute

ROOT=Path(__file__).resolve().parents[1]
FIELDS=re.compile(r'(\w+)=([0-9a-f]{8})')

def main():
 ap=argparse.ArgumentParser(description=__doc__)
 ap.add_argument('--out',type=Path,required=True);ap.add_argument('--port',default='COM22')
 ap.add_argument('--from-demo-menu',action='store_true')
 args=ap.parse_args();out=args.out.resolve();out.mkdir(parents=True,exist_ok=True)
 text='';events=[]
 with serial.Serial(args.port,230400,timeout=.1) as port,(out/'uart.log').open('w',encoding='utf-8') as log:
  def read(seconds):
   nonlocal text
   end=time.monotonic()+seconds
   while time.monotonic()<end:
    part=port.read(32768).decode('ascii',errors='replace')
    if part:text+=part;log.write(part);log.flush()
    if 'FAIL=' in text:raise RuntimeError(text[-1500:])
  def send(data):
   port.write(data);port.flush();events.append({'t':time.monotonic(),'hex':data.hex()})
  def wait(pattern,mark,timeout=30):
   end=time.monotonic()+timeout
   while time.monotonic()<end:
    read(.2)
    if pattern in text[mark:]:return
   raise RuntimeError('Timeout '+pattern+'\n'+text[-1500:])
  def transition(data,pattern,settle=4):
   mark=len(text);send(data);wait(pattern,mark)
   read(settle)
  def capture(name):
   mark=len(text);send(b'%');wait('GC hold',mark)
   target=ROOT/'logs/live_demo'/f'{name}.bmp'
   subprocess.run([sys.executable,str(ROOT/'scripts/capture_frame_jtag.py'),'--out',str(target)],cwd=ROOT,check=True)
   for suffix in ['.bmp','.bgra','.jtag.log']:
    (out/(name+suffix)).write_bytes(target.with_suffix(suffix).read_bytes())
   if name=='demo1_hardware':
    script=''
    for label,address in [('id',0xf81004fc),('state',0xf8100480),('buttons',0xf8100484)]:
     script+=f'set p [lindex [read_memory {address:#x} 32 1] 0]\necho "PAD {label}=$p"\n'
    execute(script+'resume\nshutdown\n',ROOT/'logs/live_demo/pad_status.log')
    (out/'pad_status.log').write_bytes((ROOT/'logs/live_demo/pad_status.log').read_bytes())
   send(b' ');read(.5)
  port.reset_input_buffer()
  if not args.from_demo_menu:send(b'9');read(1)
  transition(b'1','LIVE enter demo=00000001',4)
  capture('demo1_hardware')
  transition(b'c','LIVE backend demo=00000001 sw=00000001',3)
  capture('demo1_cpu')
  transition(b'h','LIVE backend demo=00000001 sw=00000000',2)
  transition(b'y','LIVE enter demo=00000002',5)
  send(b'*\x02');read(1);send(b'*\x08');read(1);send(b'*\x00');read(2)
  capture('demo2_hardware')
  transition(b'c','LIVE backend demo=00000002 sw=00000001',9)
  capture('demo2_cpu')
  transition(b't','LIVE backend demo=00000002 sw=00000000',3)
  transition(b'y','LIVE enter demo=00000001',2)
  # Leave the board in the demo selector for the user's filming session.
  send(b'q');read(1)
 rows=[]
 for line in text.replace('\r','').splitlines():
  if not line.startswith('LIVE '):continue
  row={k:int(v,16) for k,v in FIELDS.findall(line)};row['kind']=line.split()[1];rows.append(row)
 # Snapshots are printed only after the operator requests a capture hold;
 # normal moving windows have no periodic UART perturbation.
 rates=[r for r in rows if r['kind'] in ('rate','hold')]
 assert all(r['uf']==r['axi']==0 for r in rates)
 for demo in [1,2]:
  for sw in [0,1]:
   chosen=[r for r in rates if r['demo']==demo and r['sw']==sw]
   assert chosen and any(r['cpu100' if sw else 'hw100']>0 for r in chosen),(demo,sw)
 frames=[r for r in rows if r['kind']=='frame']
 assert any(r['sw']==0 and r['cmds']>0 and r['eng']>0 for r in frames)
 cpu_frames=[r for r in frames if r['sw']==1]
 assert cpu_frames and all(r['cmds']==r['eng']==0 for r in cpu_frames)
 assert any(r['demo']==2 and r['moves']>0 for r in rates)
 (out/'board_results.json').write_text(json.dumps({'events':events,'records':rows,
  'uart_control_routes_passed':True,'physical_button_presses_tested':False,
  'pixel_capture_source':'real presented framebuffer after cooperative hold'},indent=2),encoding='utf-8')
 print('Both live scenes, backend switches, movement, zero errors and captures PASS')

if __name__=='__main__':main()
