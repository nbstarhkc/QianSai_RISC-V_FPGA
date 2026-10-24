"""Capture the board's stationary, fully upgraded combat encounter after 60 s.

Call after a fresh application reload has returned to the game-center hall.
The board owns the timer and freezes the world before the JTAG framebuffer read.
"""
from pathlib import Path
from datetime import datetime
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time
import serial

ROOT=Path(__file__).resolve().parent.parent
ap=argparse.ArgumentParser(description=__doc__)
ap.add_argument('--out',type=Path,required=True)
ap.add_argument('--port',default='COM22')
ap.add_argument('--restart',action='store_true',help='Already inside the survivor application; restart the encounter')
args=ap.parse_args()
OUT=args.out.resolve();OUT.mkdir(parents=True,exist_ok=True)
log=(OUT/'combat_uart.log').open('w',encoding='utf-8',newline='\n')
text='';actions=[]
port=serial.Serial(args.port,230400,timeout=.1)
def pump(seconds):
 global text
 until=time.monotonic()+seconds
 while time.monotonic()<until:
  data=port.read(16384).decode('ascii',errors='replace')
  if data:text+=data;log.write(data);log.flush()
def send(value):
 actions.append({'time':datetime.now().astimezone().isoformat(),'ascii':value})
 port.write(value.encode('ascii'));port.flush()
try:
 pump(.3)
 if not args.restart:send('1');pump(1)
 send('@')
 started=time.monotonic()
 while time.monotonic()-started<300:
  pump(.2)
  match=re.search(r'SHOWCASE elapsed_hi=.*? axi=[0-9a-f]{8}',text,re.S)
  if match:break
 else:raise RuntimeError('No completed 60-second scene: '+text[-1500:])
 metrics={k:int(v,16) for k,v in re.findall(r'(\w+)=([0-9a-f]{8})',match[0])}
 metrics['wall_seconds']=((metrics['elapsed_hi']<<32)+metrics['elapsed_lo'])/100000000
 metrics['game_seconds']=metrics['game_frames']/60
 metrics['fps_exact']=metrics['frames']/metrics['wall_seconds']
 assert metrics['wall_seconds']>=60 and metrics['game_frames']==3600 and metrics['invincible']==1
 assert metrics['hp']>0 and metrics['kills']>0 and metrics['pickups']>0
 assert metrics['player_x']==1600*256 and metrics['player_y']==1600*256
 # One final world/HUD redraw must be presented with the completed counters.
 pump(2);send('%');pump(.6)
 assert 'GC hold' in text[-4000:],text[-1500:]
 board_capture=ROOT/'logs/showcase_capture/survivor_max_center_60s.bmp'
 capture=subprocess.run([sys.executable,str(ROOT/'scripts/capture_frame_jtag.py'),
  '--out',str(board_capture)],cwd=ROOT,capture_output=True,text=True)
 (OUT/'capture_console.log').write_text(capture.stdout+capture.stderr,encoding='utf-8')
 capture.check_returncode()
 for file in board_capture.parent.glob(board_capture.stem+'.*'):
  shutil.copy2(file,OUT/file.name)
 metadata={'captured_at':datetime.now().astimezone().isoformat(),'metrics':metrics,'actions':actions,
  'nominal_cpu_hz':100000000,'image_source':'Unaltered full 640x480 front framebuffer read via JTAG after cooperative hold',
  'conditions':{'stationary_center':True,'weapons':9,'weapon_level':11,'evolved':9,'passives':14,
   'permanent_powers':'all maximum','enemy_target':180,'enemy_health':'original game scaling',
   'enemy_ai':'normal melee pursuit and contact attack; ordinary status effects apply',
   'auto_pickup':'all real drops magnetized, original movement and collection rules',
   'invincible':True,'reward_selection':'automatic; all skills already maxed'},
  'application_sha256':hashlib.sha256((ROOT/'firmware/build/blit.bin').read_bytes()).hexdigest()}
 (OUT/'capture_metadata.json').write_text(json.dumps(metadata,ensure_ascii=False,indent=2),encoding='utf-8',newline='\n')
 print(json.dumps(metadata,ensure_ascii=False,indent=2),flush=True)
 # Keep the selected frame on the board. A space resumes the cooperative hold.
finally:
 port.close();log.close()
