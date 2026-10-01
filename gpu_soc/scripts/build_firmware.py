"""Build a DDR application and a small, fixed 32 KiB OCR boot image.
C-only builds never invoke Efinity synthesis. --init refreshes boot RAM files.
"""
import argparse
import json
import os
import re
from pathlib import Path
import struct
import subprocess
import sys
import time
import zlib

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'firmware/build'
APP_BASE = 0x00800000
APP_MAX = 0x00500000
FLASH_OFFSET = 0x00200000
APP_ABI = 2
OCR_BYTES = 32768

def run(args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)

def build(init=False, rr_prof=False):
    toolchain = os.environ.get('EFINITY_RISCV_TOOLCHAIN')
    if not toolchain:
        raise RuntimeError('EFINITY_RISCV_TOOLCHAIN is not set')
    tc = Path(toolchain)
    gcc, objcopy = tc/'riscv-none-elf-gcc.exe', tc/'riscv-none-elf-objcopy.exe'
    BUILD.mkdir(parents=True, exist_ok=True)
    if (ROOT/'game_center/scripts/build_assets.py').exists():
        run([sys.executable, ROOT/'game_center/scripts/build_assets.py'])
    # P1 smoke build has no game assets; game_center returns in P4.
    settings=json.loads((ROOT/'ip/soc/settings.json').read_text())
    if int(settings['conf']['OCRSize'])!=OCR_BYTES:
        raise RuntimeError('Generate the 32 KiB SoC IP to match firmware/link.ld first')
    fpu=settings['conf']['FPU']=="1'b1"
    double=fpu and settings['conf']['FPEXT']=="1'b1"
    isa='rv32im'+('fd' if double else 'f' if fpu else '')+'_zicsr_zifencei'
    abi='ilp32d' if double else 'ilp32f' if fpu else 'ilp32'
    base = ['-march='+isa,'-mabi='+abi,'-Os','-ffreestanding',
            '-fno-builtin','-fno-pic','-msmall-data-limit=0','-ffunction-sections',
            '-fdata-sections','-finput-charset=UTF-8','-fexec-charset=UTF-8','-Wall','-Wextra','-Werror']
    opts = [*base,'-I','firmware','-I','game_center/firmware',
            '-I','game_center/firmware/kit',
            '-I','embedded_sw/soc/bsp/efinix/EfxSapphireSoc/include']
    # The quantum-burst HAL is compiled like firmware code (firmware/game.h first)
    # but needs the generated QB headers as well.
    qb_hal_opts = [*opts,'-I','game_center/firmware/qb','-I','game_center/firmware/qb/gen']
    # The ported game sources are the branch's originals: their include names
    # ("game.h", "sprites.h") must resolve to the QB headers, not to the Kit's.
    qb_game_opts = [*base,
                    '-I','game_center/firmware/qb',
                    '-I','game_center/firmware/qb/src',
                    '-I','game_center/firmware/qb/inc',
                    '-I','game_center/firmware/qb/gen',
                    '-Wno-unused-parameter','-Wno-unused-function',
                    '-Wno-unused-variable','-Wno-sign-compare',
                    '-Wno-unused-but-set-variable']
    # P1/P2 firmware: select the application source with FW_APP (default smoke).
    sources = ['start.S', os.environ.get('FW_APP', 'smoke') + '.c']
    # Boot game center: launcher + the games ported from the other branches. They
    # are ordinary application objects (DDR text), linked into the same image.
    kit_opts = [*opts, '-I', 'game_center/firmware/kit', '-I', 'firmware/kit']
    # Kit runtime/assets: the four Kit games (SURVIVOR/SHMUP/QB/DUNGEON) and the
    # launcher are built on top of these.
    kit_runtime = [(f'firmware/kit/{n}.c',kit_opts,f'kit_{n}.o') for n in
                   ('runtime','data','math','save','visual','effects','demo','benchmark')]
    kit_runtime += [(f'firmware/kit/{n}.S',kit_opts,f'kit_{n}.o') for n in
                    ('atlas','ground','player_frames','effects_pixels')]
    kit_runtime += [(f'firmware/locale/{n}.c',kit_opts,f'loc_{n}.o') for n in
                    ('font_zh','font_big','gc_previews')]
    game_center_sources = kit_runtime + [('game_center/firmware/gc_common.c',kit_opts,'gc_common.o'),
                           ('game_center/firmware/hub.c',kit_opts,'hub.o'),
                           ('game_center/firmware/kit/hw.c',kit_opts,'kit_hw.o'),
                           ('game_center/firmware/kit/memory.c',kit_opts,'kit_memory.o'),
                           ('game_center/firmware/kit/realtime.c',kit_opts,'kit_realtime.o'),
                           ('game_center/firmware/kit/game.c',kit_opts,'kit_game.o'),
                           ('game_center/firmware/kit/render.c',kit_opts,'kit_render.o'),
                           ('game_center/firmware/kit/tile.c',kit_opts,'kit_tile.o'),
                           ('game_center/firmware/kit/affine.c',kit_opts,'kit_affine.o'),
                           ('game_center/firmware/game_shmup_branch.c',kit_opts,'game_shmup_branch.o'),
                           ('game_center/firmware/game_ecs_branch.c',kit_opts,'game_ecs_branch.o')]
    # quantum-burst: the branch's own qb/src (MIT) + the game-center HAL.
    qb_sources = ['game_center/firmware/qb/src/actor.c',
                  'game_center/firmware/qb/src/assert.c',
                  'game_center/firmware/qb/src/camera.c',
                  'game_center/firmware/qb/src/managed_actor.c',
                  'game_center/firmware/qb/src/stage.c',
                  'game_center/firmware/qb/src/utilities.c',
                  'game_center/firmware/qb/src/actors/player.c',
                  'game_center/firmware/qb/src/actors/enemies/mine.c',
                  'game_center/firmware/qb/src/actors/enemies/homing_mine.c',
                  'game_center/firmware/qb/src/game/credits.c',
                  'game_center/firmware/qb/src/game/load.c',
                  'game_center/firmware/qb/src/game/logo.c',
                  'game_center/firmware/qb/src/game/menu.c',
                  'game_center/firmware/qb/src/game/play.c',
                  'game_center/firmware/qb/src/game/state.c',
                  'game_center/firmware/qb/src/main.c']
    # Object names are prefixed so the game's own main.c cannot collide with
    # firmware/main.c (both would otherwise be main.o).
    game_center_sources += [(s,qb_game_opts,'qb_'+Path(s).stem+'.o') for s in qb_sources]
    game_center_sources += [('game_center/firmware/qb/qb_hal.c',qb_hal_opts,'qb_hal.o'),
                            ('game_center/firmware/qb/qb_entry.c',qb_hal_opts,'qb_entry.o')]
    rr = 'game_center/firmware/rrootage'
    kit = 'game_center/firmware/kit'
    rr_opts = [*base, '-DRR_BOARD', '-DRR_GAME_CENTER', '-DRR_NO_CFU', '-Dscore=rr_score',
               '-ffp-contract=off', '-I', rr, '-I', kit, '-include', rr+'/rr_board.h',
               '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-unused-variable',
               '-Wno-unused-but-set-variable', '-Wno-misleading-indentation']
    # Diagnostic build: per-primitive CLINT-timed counters inside the rRootage
    # draw path. Never used for the shipped image (each timed call costs two
    # peripheral reads).
    rr_prof_opts = (['-DRR_BOSS_PROF', '-DRR_BULLET_PROF', '-DRR_FRAG_PROF', '-DRR_WIDE_PROF']
                    if rr_prof else [])
    # Diagnostic only: keep the fragment loop but skip the line drawing, to split
    # an explosion frame's CPU cost into loop/data reads vs line geometry.
    if os.environ.get('RR_FRAG_NOOP'):
        rr_prof_opts += ['-DRR_FRAG_NOOP']
    if os.environ.get('RR_FRAG_SAMPLE'):
        rr_prof_opts += ['-DRR_FRAG_SAMPLE']
    # A/B the line math implementation (integer libgcc vs hardware double).
    if os.environ.get('RR_LEGACY_LINEMATH'):
        rr_prof_opts += ['-DRR_LEGACY_LINEMATH']
    if os.environ.get('RR_LINE_SPLIT'):
        rr_prof_opts += ['-DRR_LINE_SPLIT']
    # Diagnostic only: dump the 32 PER1 engine/shared-port event counters from
    # the rRootage telemetry so the engine bottleneck can be attributed on board
    # (sampler vs write beats vs DDR read/write stalls).
    if os.environ.get('RR_ENGINE_PROF'):
        rr_prof_opts += ['-DRR_ENGINE_PROF']
    # A/B the load-time BulletML constant fold (see bml_fold_pool in bml_vm.c):
    # set RR_NO_FOLD=1 to build the "fold off" arm for a same-conditions board
    # comparison. The two arms must produce identical desc_hash on host.
    if os.environ.get('RR_NO_FOLD'):
        rr_prof_opts += ['-DRR_NO_FOLD']
    # A/B the QMTH APB leaf on the same bitstream: RR_NO_QMTH=1 compiles the
    # leaf out so bml_f_mul/bml_f_div take the bit-identical software path.
    # Verify build for the flattened formula stream: bml_number double-runs
    # fx_run and fx_eval per call and prints mismatches (RR_FLAT_VERIFY=1).
    if os.environ.get('RR_FLAT_VERIFY'):
        rr_prof_opts += ['-DRR_FLAT_VERIFY']
    if os.environ.get('RR_QSCR_NOEXEC'):
        rr_prof_opts += ['-DRR_QSCR_NOEXEC']
    if os.environ.get('RR_NO_QMTH'):
        rr_prof_opts += ['-DRR_NO_QMTH']
    # Fixed-length perf replay: records per-frame phase timings into perf_rows[]
    # and prints the RR_WIDE_PROF / *PROF counters (g_p_lin, g_rw_mul, ...) that
    # are otherwise unreachable -- frame_sim.c gates every one of those prints on
    # RR_PERF_REPLAY, and nothing in this repo ever defined it. Set RR_PERF=1 to
    # build the instrumented image used to attribute per-frame cost on board.
    if os.environ.get('RR_PERF'):
        rr_prof_opts += ['-DRR_PERF_REPLAY']
    rr_opts += rr_prof_opts
    for n in ['bml_vm','foe_sim','player_sim','shot_sim','frag_sim','draw2_sim','letter_sim','frame_sim','rr_format','rr_bench']:
        game_center_sources.append((rr+'/'+n+'.c',rr_opts,'rr_'+n+'.o'))
    game_center_sources.append((rr+'/rr_port.c', [*opts,'-I',rr,*rr_prof_opts], 'rr_port.o'))
    objs=[]
    gc_opts = list(opts)
    if os.environ.get('GC_AUTOLAUNCH_RR'):
        gc_opts.append('-DGC_AUTOLAUNCH_RR')
    for source in ['firmware/'+s for s in sources]:
        obj=BUILD/(Path(source).stem+'.o')
        run([gcc,*(gc_opts if source.endswith('gcenter.c') else opts),'-c',source,'-o',obj]); objs.append(obj)
    for source, copts, name in game_center_sources:
        # P1 smoke build: game-center sources are absent; skip whatever is missing.
        if not (ROOT/source).exists():
            continue
        obj=BUILD/name
        run([gcc,*copts,'-c',source,'-o',obj]); objs.append(obj)
    # Thunder Shmup sprite atlas, packed by game_center/scripts/make_shmup_assets.py.
    # --rename-section keeps 90 KiB of art out of OCR: link.ld sends a plain .data
    # to the 44 KiB hot region, while .rodata.* stays in DDR with the application.
    def add_blob(src, dst, section):
        if not src.exists():
            # P1 smoke build: game asset blobs are absent; skip them.
            print(f'[build] skip missing blob {src.name}')
            return
        out=BUILD/dst
        subprocess.run([str(tc/'riscv-none-elf-objcopy.exe'),'-I','binary','-O','elf32-littleriscv','-B','riscv',
             '--rename-section',f'.data={section},alloc,load,readonly,data,contents',
             src.name,str(out)],cwd=src.parent,check=True)
        objs.append(out)

    add_blob(ROOT/'game_center'/'assets'/'build'/'gc_sh_atlas_z.bin', 'gc_sh_atlas_z.o', '.rodata.gcshz')
    add_blob(ROOT/'game_center'/'assets'/'build'/'gc_ecs_atlas_z.bin', 'gc_ecs_atlas_z.o', '.rodata.gcecsaz')
    add_blob(ROOT/'game_center'/'assets'/'build'/'gc_ecs_tiles_z.bin', 'gc_ecs_tiles_z.o', '.rodata.gcecstz')
    add_blob(ROOT/'game_center'/'assets'/'build'/'gc_ascii8_z.bin', 'gc_ascii8_z.o', '.rodata.gcfontz')
    # quantum-burst art: sprite/font atlases + the compressed stage index plane.
    # All of it is Z_FIXED deflate and expanded into the DMA window at start.
    add_blob(BUILD/'qb_ship_z.bin', 'qb_ship_z.o', '.rodata.qbshipz')
    add_blob(BUILD/'qb_mine_z.bin', 'qb_mine_z.o', '.rodata.qbminez')
    add_blob(BUILD/'qb_title_z.bin', 'qb_title_z.o', '.rodata.qbtitlez')
    add_blob(BUILD/'qb_font_z.bin', 'qb_font_z.o', '.rodata.qbfontz')
    add_blob(BUILD/'qb_stage_z.bin', 'qb_stage_z.o', '.rodata.qbstagez')
    add_blob(BUILD/'qb_stage_pal.bin', 'qb_stage_pal.o', '.rodata.qbstagepal')
    for n in ('atlas','barrage'):
        add_blob(ROOT/f'game_center/assets/build/rr_{n}_z.bin',f'rr_{n}_z.o','.rodata.rrassets')
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax,--gc-sections',
         '-Wl,-T,firmware/link.ld','-Wl,-Map,firmware/build/blit.map',*objs,
         '-lm','-lc','-lgcc','-o',BUILD/'blit.elf'])
    run([objcopy,'-O','binary',BUILD/'blit.elf',BUILD/'blit.bin'])
    payload=(BUILD/'blit.bin').read_bytes()
    if not 0<len(payload)<=APP_MAX: raise RuntimeError('DDR application exceeds reserved image region')
    header=struct.pack('<7I',0x31505041,APP_ABI,APP_BASE,APP_BASE,len(payload),zlib.crc32(payload),0)
    (BUILD/'app.flash.bin').write_bytes(header+struct.pack('<I',zlib.crc32(header))+payload)
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax','-Wl,-T,firmware/boot/link.ld',
         'firmware/boot/start.S','firmware/boot/main.c','-o',BUILD/'boot.elf'])
    run([objcopy,'-O','binary',BUILD/'boot.elf',BUILD/'boot.bin'])
    run([gcc,*opts,'-nostdlib','-nostartfiles','-Wl,--no-relax','-Wl,-Ttext=0xf9001000',
         'firmware/boot/reload.S','-o',BUILD/'reload.elf'])
    run([objcopy,'-O','binary',BUILD/'reload.elf',BUILD/'reload.bin'])
    run([tc/'riscv-none-elf-size.exe',BUILD/'blit.elf',BUILD/'boot.elf'])
    (BUILD/'layout.json').write_text(json.dumps({'app_base':APP_BASE,'flash_offset':FLASH_OFFSET,
        'app_bytes':len(payload),'crc32':zlib.crc32(payload),'ocr_bytes':OCR_BYTES,
        'isa':isa,'abi':abi,'app_abi':APP_ABI},indent=2)+'\n')
    if init:
        boot=(BUILD/'boot.bin').read_bytes()
        if len(boot)>3072: raise RuntimeError('Boot code overlaps reserved boot stack')
        ram=boot+bytes(OCR_BYTES-len(boot))
        netlist=(ROOT/'ip/soc/source/hardware/netlist/EfxSapphireSoc.v').read_text()
        banks=re.findall(r'reg \[7:0\] ram_symbol(\d+) \[0:(\d+)\]',netlist)
        lanes=len(banks)
        if lanes not in (4,8) or any(int(n)!=i or int(depth)+1!=OCR_BYTES//lanes for i,(n,depth) in enumerate(banks)):
            raise RuntimeError('Unexpected generated OCR bank geometry')
        for directory in [ROOT,ROOT/'ip/soc',ROOT/'ip/soc/source/hardware/netlist']:
            directory.mkdir(parents=True,exist_ok=True)
            for lane in range(lanes):
                target=directory/f'EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol{lane}.bin'
                text=''.join(f'{b:08b}\n' for b in ram[lane::lanes])
                target.write_text(text,encoding='ascii')
                if target.read_text()!=text: raise RuntimeError(f'Boot init verification failed: {target}')
        print('32 KiB OCR initializes the bootloader only. Application is a separate Flash/DDR image.')
    return len(payload)

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--init',action='store_true')
    ap.add_argument('--rr-prof',action='store_true',
                    help='add rRootage per-primitive timers (diagnostic only)')
    args=ap.parse_args();t=time.monotonic();n=build(args.init,args.rr_prof)
    print(f'Built {n} application bytes in {time.monotonic()-t:.1f}s; no synthesis invoked.')
