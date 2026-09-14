# PC companion for BLOB SURVIVORS: real-time keyboard control over the board's
# UART plus frame capture - the firmware's 'P' command streams the presented
# frame, and this tool reassembles it into a BMP so the image can be inspected.
#
# NOTE: for PLAYING, use scripts/board_window.py (or double-click Play.bat). That is
# the keyboard window and it is input-only: no image uplink, so the board spends
# nothing on UART and you watch the game on the HDMI monitor. This tool is kept for
# FILE-based verification (P dumps written to logs/frames) and for scripted runs.
#
# This tool reads key state with GetAsyncKeyState, which is GLOBAL - it reacts to the
# keyboard even when its terminal is not focused, so do not run it at the same time as
# board_window.py: both would stream direction masks and fight each other.
#
# Run with any Python that has pyserial (Efinity's bundled python works too).
#   Interactive : python scripts/game_shell.py --port COM22
#   Program+obs : python scripts/game_shell.py --port COM22 --load --observe 60
# Keys: a/d/w/x or arrows move (hold = OS auto-repeat), f/space confirm draft,
#       r restart, t toggle HW/SW, o autopilot, p/P dump a frame, q quit.
import argparse
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

root=Path(__file__).resolve().parent.parent
os.chdir(root)
efinity_home=os.environ.get('EFINITY_HOME')

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--port',default='COM22')
parser.add_argument('--baud',type=int,default=230400)
parser.add_argument('--load',action='store_true',help='JTAG-program outflow/riscv_hdmi.bit first')
parser.add_argument('--observe',type=float,default=0,help='non-interactive: run N seconds, auto-grab frames, exit')
parser.add_argument('--grab-every',type=float,default=8.0)
parser.add_argument('--dir',default='logs/frames')
args=parser.parse_args()

import serial
try:
    import msvcrt
except ImportError:
    msvcrt=None

outdir=root/args.dir
outdir.mkdir(parents=True,exist_ok=True)

def jtag_load():
    if not efinity_home: raise SystemExit('EFINITY_HOME is not set')
    bit=root/'outflow/riscv_hdmi.bit'
    if not bit.exists(): raise SystemExit('missing '+str(bit))
    pgm=os.path.normpath(str(Path(efinity_home)/'pgm'/'bin'/'ftdi_pgm.bat'))
    targets=subprocess.run(['cmd','/d','/c',pgm,'--list_usb'],capture_output=True,text=True).stdout
    urls=re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)',targets)
    if len(urls)!=1: raise SystemExit('expected one FT4232H JTAG channel, got %r'%urls)
    print('JTAG loading',bit)
    out=subprocess.run(['cmd','/d','/c',pgm,str(bit),'-m','jtag','--url',urls[0],
        '--board_profile','Generic Board Profile Using FT4232H','--jtag_clock_freq','6000000'],
        capture_output=True,text=True).stdout
    if 'finished with JTAG programming' not in out: raise SystemExit('JTAG load failed:\n'+out)
    print('JTAG load ok')

rawlog=None
KEYMAP={'f':'f',' ':'f','r':'r','t':'t','o':'o','p':'P','P':'P'}   # taps only; movement streams the held mask

def write_bmp(path,w,h,rgb332,scale=4):
    W,H=w*scale,h*scale
    row_size=(W*3+3)//4*4
    pixels=bytearray()
    for y in range(H-1,-1,-1):                     # BMP is bottom-up
        sy=y//scale
        row=bytearray()
        base=sy*w
        for x in range(W):
            v=rgb332[base+x//scale]
            row+=bytes(((v&3)*255//3,((v>>2)&7)*255//7,((v>>5)&7)*255//7))  # BMP wants B,G,R
        row+=b'\x00'*(row_size-len(row))
        pixels+=row
    fh=14+40+len(pixels)
    bmp=bytearray()
    bmp+=struct.pack('<2sIHHI',b'BM',fh,0,0,14+40)
    bmp+=struct.pack('<IiiHHIIiiII',40,W,H,1,24,0,len(pixels),2835,2835,0,0)
    bmp+=pixels
    Path(path).write_bytes(bmp)

def held_mask():
    # real key state via Win32 - works whether or not the console has focus
    try:
        import ctypes
        u=ctypes.windll.user32
    except Exception:
        return 0
    m=0
    if u.GetAsyncKeyState(0x41)&0x8000 or u.GetAsyncKeyState(0x25)&0x8000: m|=1   # A/Left
    if u.GetAsyncKeyState(0x44)&0x8000 or u.GetAsyncKeyState(0x27)&0x8000: m|=2   # D/Right
    if u.GetAsyncKeyState(0x57)&0x8000 or u.GetAsyncKeyState(0x26)&0x8000: m|=4   # W/Up
    if u.GetAsyncKeyState(0x53)&0x8000 or u.GetAsyncKeyState(0x28)&0x8000: m|=8   # S/Down
    return m

class Framer:
    """Reassembles the banded FRM2 frame records the firmware streams.

    Firmware sends the presented framebuffer as W x band_h RGB332 bands, each
    independently checksummed, so one dropped UART byte costs only that band.
    Bands accumulate here and are written out as one native-resolution BMP once
    every band of a frame has arrived.
    """
    def __init__(self):
        self.buf=bytearray(); self.n=0; self.saved=0
        self.bands={}
    def feed(self,data,port):
        self.buf+=data
        while True:
            i=self.buf.find(b'FRM2')
            if i<0:
                if len(self.buf)>4:                   # keep a tail in case of split tag
                    self.emit_text(bytes(self.buf[:-3])); del self.buf[:-3]
                return
            if i: self.emit_text(bytes(self.buf[:i])); del self.buf[:i]
            if len(self.buf)<12: return
            w=struct.unpack('<H',bytes(self.buf[4:6]))[0]
            h=struct.unpack('<H',bytes(self.buf[6:8]))[0]
            band=self.buf[8]; nbands=self.buf[9]
            band_h=struct.unpack('<H',bytes(self.buf[10:12]))[0]
            need=4+8+w*band_h+10
            if len(self.buf)<need: return
            body=bytes(self.buf[12:12+w*band_h])
            tail=bytes(self.buf[12+w*band_h:12+w*band_h+8])
            del self.buf[:need]
            if len(tail)<8:
                print('! short band tail'); return
            want=int(tail,16)
            if sum(body)!=want:
                print('! band %d checksum mismatch (dropped)'%band); return
            self.bands[band]=body
            print('[band %d/%d ok]'%(band+1,nbands),flush=True)
            if len(self.bands)==nbands:
                full=b''.join(self.bands[k] for k in range(nbands))
                self.bands={}
                self.saved+=1
                path=outdir/('frame_%s_%02d.bmp'%(time.strftime('%H%M%S'),self.saved))
                write_bmp(path,w,h,full,scale=1)
                print('[frame %d saved -> %s (%dx%d)]'%(self.saved,path,w,h),flush=True)
    def emit_text(self,chunk):
        if not chunk: return
        print(chunk.decode('ascii',errors='replace'),end='',flush=True)

def main():
    global last_q, rawlog
    last_q=0.0
    last_mask=0
    if args.load: jtag_load()
    framer=Framer()
    rawlog=open(outdir/('raw_%s.bin'%time.strftime('%H%M%S')),'wb')
    with serial.Serial(args.port,args.baud,timeout=0.05) as port:
        deadline=time.monotonic()+args.observe if args.observe else None
        next_grab=time.monotonic()+2.0
        print('connected %s @ %d - q quits, p grabs a frame'%(args.port,args.baud))
        while True:
            data=port.read(4096)
            if data and rawlog is not None: rawlog.write(data)
            if data: framer.feed(data,port)
            if not args.observe:
                m=held_mask()
                if m!=last_mask:
                    port.write(b'*'+bytes([m])); last_mask=m
            if msvcrt and not args.observe and msvcrt.kbhit():
                ch=msvcrt.getwch()
                if ch in ('\x00','\xe0') and msvcrt.kbhit():
                    ch='\xe0'+msvcrt.getwch()
                if ch=='q':                    # double-tap q exits; mashing wasd brushes q
                    now=time.monotonic()
                    if now-last_q<0.6: print(); return
                    last_q=now; print('[再按一次 Q 退出]')
                    continue
                key=KEYMAP.get(ch)
                if key: port.write(key.encode())
            if deadline:
                if time.monotonic()>deadline: print('[observe window over]'); return
                if time.monotonic()>=next_grab:
                    port.write(b'P'); next_grab=time.monotonic()+args.grab_every
            time.sleep(0.01)

if __name__=='__main__':
    main()
