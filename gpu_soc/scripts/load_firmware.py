"""Load an existing C application binary directly into DDR, without synthesis.
Run after Efinity setup.bat. Requires a configured FPGA with DDR calibrated.
"""
import argparse
import time
from build_firmware import BUILD, ROOT
from jtag_reload import load_ddr

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--image',type=str,default=str(BUILD/'blit.bin'))
    ap.add_argument('--port',default='COM22');ap.add_argument('--baud',type=int,default=230400)
    ap.add_argument('--observe',type=float,default=0)
    args=ap.parse_args()
    load_ddr(args.image)
    if args.observe:
        import serial
        with serial.Serial(args.port,args.baud,timeout=.2) as port:
            deadline=time.monotonic()+args.observe;data=bytearray()
            while time.monotonic()<deadline:data.extend(port.read(4096))
        text=data.decode('ascii',errors='replace')
        (ROOT/'logs/fwload_uart.log').write_text(text,encoding='utf-8');print(text)
if __name__=='__main__':main()
