"""Store the separate application at Flash 0x200000 and optionally update FPGA boot.
Verifies each write by reading it back. Uses JTAG Bridge, then restores the game
bitstream over JTAG. A physical reset/power cycle is still needed to prove cold boot.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import zlib
import struct
from build_firmware import ROOT, BUILD, APP_BASE, APP_MAX, FLASH_OFFSET, APP_ABI

def decode_hex(path):
    return bytes(int(line.strip(),16) for line in path.read_text().splitlines() if line.strip())

def validate_app(data):
    if len(data)<32: raise ValueError('Application header missing')
    h=struct.unpack('<8I',data[:32])
    if h[:4]!=(0x31505041,APP_ABI,APP_BASE,APP_BASE) or not 0<h[4]<=APP_MAX or len(data)!=32+h[4]:
        raise ValueError('Invalid application memory map or length')
    if zlib.crc32(data[:28])!=h[7] or zlib.crc32(data[32:])!=h[5]:
        raise ValueError('Application CRC mismatch')

def validate_programmer_result(returncode, output, required=None):
    # Some Efinity failures print ERROR/aborting but still exit with code zero.
    if returncode or re.search(r'\b(?:ERROR|aborting)\b|Command timeout', output, re.I):
        raise RuntimeError(output[-3000:])
    if required and required not in output:
        raise RuntimeError('Programmer did not confirm '+required+'\n'+output[-3000:])

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--image', type=str, default=None, help='path to app.flash.bin')
    ap.add_argument('--configuration',action='store_true',help='also store FPGA+OCR bootloader at Flash address zero')
    ap.add_argument('--jtag-clock',type=int,choices=(1000000,3000000,6000000),default=6000000,
                    help='JTAG clock in Hz; use 3000000 for a slower programming retry')
    ap.add_argument('--unchanged-status-guard',action='store_true',
                    help='verify and skip redundant EF6017 status writes (Efinity WEL timeout workaround)')
    ap.add_argument('--timeout',type=int,default=900,
                    help='per-step programmer timeout in seconds. A 4.9 MB verify-as-it-writes '
                         'pass can exceed the old hard 180 s cap and, worse, leave the application '
                         'slot half written when the parent kills the programmer mid-page.')
    ap.add_argument('--readback-only',action='store_true',
                    help='do not write anything: read the application slot back and compare it with '
                         '--image. Recovery check for a run that was interrupted after the '
                         'programmer had already verified the write.')
    args=ap.parse_args()
    ef=Path(os.environ['EFINITY_HOME']);pgm=ef/'pgm/bin/ftdi_pgm.bat'
    setup_bat=ef/'bin/setup.bat'
    image=Path(args.image) if args.image else BUILD/'app.flash.bin'
    if args.image is None and not image.exists():
        image=ROOT/'prebuilt/app.flash.bin'
    app=image.read_bytes();validate_app(app)
    bit=ROOT/'outflow/riscv_hdmi.bit'
    config=ROOT/'outflow/riscv_hdmi.hex'
    if not bit.exists() or not config.exists():
        bit=ROOT/'prebuilt/riscv_hdmi.bit'
        config=ROOT/'prebuilt/riscv_hdmi.hex'
    if not bit.exists() or not config.exists():
        raise FileNotFoundError('FPGA configuration missing from outflow and prebuilt')
    config_data=decode_hex(config)
    if len(config_data)>FLASH_OFFSET:raise ValueError('FPGA configuration overlaps application slot')
    if FLASH_OFFSET+len(app)>8*1024*1024:raise ValueError('Application exceeds physical 8 MiB Flash')
    logdir=ROOT/'logs'/time.strftime('flash_%Y%m%d_%H%M%S');logdir.mkdir(parents=True)
    app_hex=logdir/'app.hex';app_hex.write_text(''.join(f'{b:02X}\n' for b in app))
    ef_python = ef / 'python311/bin/python.exe'
    ef_pgm_py = ef / 'pgm/bin/efx_pgm/ftdi_program.py'
    env = os.environ.copy()
    ef_str = str(ef).replace('\\', '/')
    env['PATH'] = f'{ef_str}/python311/bin;{ef_str}/bin;{ef_str}/pgm/bin;{ef_str}/debugger/bin;' + env.get('PATH', '')
    env['PYTHONHOME'] = f'{ef_str}/python311'
    env['PYTHONPATH'] = f'{ef_str}/debugger/bin;{ef_str}/pgm/bin'
    env['EFINITY_HOME'] = ef_str
    env['EFXPGM_HOME'] = f'{ef_str}/pgm'
    env['EFXDBG_HOME'] = f'{ef_str}/debugger'
    env['EFINITY_USER_DIR_INI'] = os.environ.get('LOCALAPPDATA', '').replace('\\', '/') + '/efinity/user_dir.ini'

    def run(params,name,required=None):
        launcher=[str(ef_python),str(ROOT/'scripts/flash_programmer_guard.py'),*map(str,params)]
        r=subprocess.run(launcher,cwd=ROOT,env=env,capture_output=True,text=True,errors='replace',timeout=args.timeout)
        text=r.stdout+r.stderr;(logdir/name).write_text(text,encoding='utf-8')
        validate_programmer_result(r.returncode,text,required)
        return text
    targets=run(['--list_usb'],'usb.log')
    urls=re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)',targets)
    if len(urls)!=1:raise RuntimeError('Expected one FT4232H JTAG interface')
    common=['--url',urls[0],'--board_profile','Generic Board Profile Using FT4232H','--jtag_clock_freq',str(args.jtag_clock)]
    run([ef/'pgm/fli/titanium/u10660A79.bit','-m','jtag',*common],'bridge.log')
    writes=[(FLASH_OFFSET,app_hex,app,'app')]
    if args.configuration:writes.append((0,config,config_data,'configuration'))
    try:
        for addr,path,expected,name in writes:
            # Preserve the complete sectors touched by erase/write for recovery.
            n=(len(expected)+65535)//65536*65536
            if not args.readback_only:
                run(['-m','jtag_bridge','--jtag_bridge_mode','read','--address',addr,'--num_bytes',n,'-o',logdir/(name+'_before.hex'),*common],name+'_backup.log')
                run([path,'-m','jtag_bridge','--jtag_bridge_mode','all','--verify_method','hostx1','--address',addr,*common],name+'_write.log','Flash verify successful')
            readback=logdir/(name+'_readback.hex')
            run(['-m','jtag_bridge','--jtag_bridge_mode','read','--address',addr,'--num_bytes',len(expected),'-o',readback,*common],name+'_read.log')
            if decode_hex(readback)!=expected:raise RuntimeError(name+' Flash readback mismatch')
            print(f'{name}: {len(expected)} bytes stored at 0x{addr:08x}; readback identical.',flush=True)
    finally:
        run([bit,'-m','jtag',*common],'restore_fpga.log')
    print('Flash images verified; game FPGA restored over JTAG. Logs:',logdir)
if __name__=='__main__':main()
