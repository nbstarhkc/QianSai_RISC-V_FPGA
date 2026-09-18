"""Build a DDR application and a small, fixed 64 KiB OCR boot image.
C-only builds never invoke Efinity synthesis. --init refreshes boot RAM files.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import subprocess
import time
import zlib

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'firmware/build'
APP_BASE = 0x00800000
APP_MAX = 0x00500000
FLASH_OFFSET = 0x00200000

def run(args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)

def build(init=False):
    toolchain = os.environ.get('EFINITY_RISCV_TOOLCHAIN')
    if not toolchain:
        raise RuntimeError('EFINITY_RISCV_TOOLCHAIN is not set')
    tc = Path(toolchain)
    gcc, objcopy = tc/'riscv-none-elf-gcc.exe', tc/'riscv-none-elf-objcopy.exe'
    BUILD.mkdir(parents=True, exist_ok=True)
    opts = ['-march=rv32im_zicsr_zifencei','-mabi=ilp32','-Os','-ffreestanding',
            '-fno-builtin','-fno-pic','-msmall-data-limit=0','-ffunction-sections',
            '-fdata-sections','-finput-charset=UTF-8','-fexec-charset=UTF-8','-Wall','-Wextra','-Werror','-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include']
    sources = ['start.S','hw.c','render.c','game.c','main.c','realtime.c','tile.c','memory.c','affine.c','kit/visual.c','kit/demo.c','kit/benchmark.c','kit/runtime.c','kit/math.c','kit/save.c','kit/data.c','kit/atlas.S','kit/ground.S','kit/player_frames.S','kit/effects.c','kit/effects_pixels.S','locale/font_zh.c']
    objs=[]
    for source in sources:
        obj=BUILD/(Path(source).stem+'.o')
        run([gcc,*opts,'-c','firmware/'+source,'-o',obj]); objs.append(obj)
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax',
         '-Wl,-T,firmware/link.ld','-Wl,-Map,firmware/build/blit.map',*objs,
         '-lgcc','-o',BUILD/'blit.elf'])
    run([objcopy,'-O','binary',BUILD/'blit.elf',BUILD/'blit.bin'])
    payload=(BUILD/'blit.bin').read_bytes()
    if not 0<len(payload)<=APP_MAX: raise RuntimeError('DDR application exceeds reserved image region')
    header=struct.pack('<7I',0x31505041,1,APP_BASE,APP_BASE,len(payload),zlib.crc32(payload),0)
    (BUILD/'app.flash.bin').write_bytes(header+struct.pack('<I',zlib.crc32(header))+payload)
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax','-Wl,-T,firmware/boot/link.ld',
         'firmware/boot/start.S','firmware/boot/main.c','-o',BUILD/'boot.elf'])
    run([objcopy,'-O','binary',BUILD/'boot.elf',BUILD/'boot.bin'])
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax','-Wl,-Ttext=0xf9001000',
         'firmware/boot/reload.S','-o',BUILD/'reload.elf'])
    run([objcopy,'-O','binary',BUILD/'reload.elf',BUILD/'reload.bin'])
    run([tc/'riscv-none-elf-size.exe',BUILD/'blit.elf',BUILD/'boot.elf'])
    (BUILD/'layout.json').write_text(json.dumps({'app_base':APP_BASE,'flash_offset':FLASH_OFFSET,
        'app_bytes':len(payload),'crc32':zlib.crc32(payload),'ocr_bytes':65536},indent=2)+'\n')
    if init:
        settings=json.loads((ROOT/'ip/soc/settings.json').read_text())
        if int(settings['conf']['OCRSize'])!=65536: raise RuntimeError('Generate the 64 KiB SoC IP first')
        boot=(BUILD/'boot.bin').read_bytes()
        if len(boot)>3072: raise RuntimeError('Boot code overlaps reserved boot stack')
        ram=boot+bytes(65536-len(boot))
        for directory in [ROOT,ROOT/'ip/soc',ROOT/'ip/soc/source/hardware/netlist']:
            directory.mkdir(parents=True,exist_ok=True)
            for lane in range(4):
                target=directory/f'EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol{lane}.bin'
                text=''.join(f'{b:08b}\n' for b in ram[lane::4])
                target.write_text(text,encoding='ascii')
                if target.read_text()!=text: raise RuntimeError(f'Boot init verification failed: {target}')
        print('64 KiB OCR initializes the bootloader only. Application is a separate Flash/DDR image.')
    return len(payload)

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--init',action='store_true')
    args=ap.parse_args();t=time.monotonic();n=build(args.init)
    print(f'Built {n} application bytes in {time.monotonic()-t:.1f}s; no synthesis invoked.')
