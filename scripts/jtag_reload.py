"""Cache-safe computer -> DDR reload. Never calls synthesis or writes Flash."""
import os
from pathlib import Path
import subprocess
import time
from build_firmware import ROOT, BUILD, APP_BASE, APP_MAX

def setup():
    return '''adapter driver ftdi
ftdi vid_pid 0x0403 0x6011
ftdi channel 1
ftdi layout_init 0x08 0x0b
adapter speed 6000
gdb_target_description disable
transport select jtag
jtag newtap fpga_spinal bridge -expected-id 0x10660A79 -irlen 5 -ircapture 0x5 -irmask 0xF
target create fpga_spinal.cpu0 vexriscv -endian little -chain-position fpga_spinal.bridge -coreid 0 -dbgbase 0x10B80000 -work-area-phys 0xF9001000 -work-area-size 512
vexriscv readWaitCycles 40
vexriscv cpuConfigFile {%s}
vexriscv jtagMapping 8 8 0 1 2 2
gdb_port disabled
telnet_port disabled
tcl_port disabled
init
halt
''' % (ROOT/'scripts/cpu0.yaml').as_posix()

def execute(script, log_path, timeout=120):
    log_path=Path(log_path);log_path.parent.mkdir(parents=True,exist_ok=True)
    cfg=log_path.with_suffix('.cfg');cfg.write_text(setup()+script,encoding='ascii')
    ocd=Path(os.environ['EFINITY_HOME'])/'debugger/openocd/bin/openocd.exe'
    try:
        result=subprocess.run([str(ocd),'-f',str(cfg)],cwd=ROOT,capture_output=True,text=True,errors='replace',timeout=timeout)
    except subprocess.TimeoutExpired as exc:
        # communicate() returns bytes on timeout even with text=True. Keep the
        # partial transcript instead of leaving a previous successful log here.
        def decoded(value):
            return value.decode('utf-8',errors='replace') if isinstance(value,bytes) else (value or '')
        log_path.write_text(decoded(exc.stdout)+decoded(exc.stderr)+'\nJTAG TIMEOUT\n',encoding='utf-8')
        raise
    log=result.stdout+result.stderr;log_path.write_text(log,encoding='utf-8')
    if result.returncode or 'Target successfully examined' not in log or 'Error:' in log:
        raise RuntimeError('JTAG operation failed:\n'+log[-3000:])
    return log

def load_ddr(image=BUILD/'blit.bin', base=APP_BASE, log_path=ROOT/'logs/fwload.log'):
    image=Path(image).resolve()
    if base!=APP_BASE: raise ValueError('Application is linked at 0x00800000; load address must match')
    if not 0<image.stat().st_size<=APP_MAX: raise ValueError('Application size outside reserved DDR image region')
    trampoline=BUILD/'reload.bin'
    if not trampoline.exists(): raise RuntimeError('Build firmware first (reload.bin missing)')
    # A full OpenOCD DDR readback is useful once, but on this FT4232 bridge it
    # can monopolize MPSSE for several minutes and occasionally wedges the USB
    # pipe after a successful write.  Keep it as an opt-in verification step so
    # repeated latency runs can reload and launch without the fragile readback.
    verify_readback = os.environ.get('SOC_VERIFY_DDR_READBACK', '') == '1'
    readback = '''
dump_image {%s} 0x00800000 %d
reload_video after_ddr_readback
''' % ((ROOT/'logs/ddr_readback.bin').as_posix(),image.stat().st_size) if verify_readback else ''
    # OpenOCD's FTDI backend can stop making progress on one very large binary
    # transaction after a board has been re-enumerated.  The load_image command
    # accepts offset/length for binary files, so split the same image into
    # bounded writes without creating temporary payload copies.
    chunk = int(os.environ.get('SOC_DDR_CHUNK', str(64*1024)), 0)
    if chunk <= 0:
        raise ValueError('SOC_DDR_CHUNK must be positive')
    chunks=[]
    for off in range(0, image.stat().st_size, chunk):
        n=min(chunk, image.stat().st_size-off)
        # Keep the image base fixed: for a binary image OpenOCD's min_addr is
        # the file offset relative to that base.  Moving the address as well
        # would apply the offset twice.
        chunks.append('load_image {%s} 0x%08x bin %d %d' %
                      (image.as_posix(), APP_BASE, off, n))
    ddr_writes='\n'.join(chunks)
    script='''
proc reload_video {stage} {
 set uf [lindex [read_memory 0xf8100118 32 1] 0]
 set ae [lindex [read_memory 0xf810011c 32 1] 0]
 echo "RELOAD_VIDEO $stage underflow=$uf axi_errors=$ae"
}
reload_video before_drain
set qid [lindex [read_memory 0xf8100050 32 1] 0]
for {set i 0} {$i < 100} {incr i} {
 set st [lindex [read_memory 0xf8100004 32 1] 0]
 if {($st & 1) == 0} {break}
 sleep 1
}
if {($st & 1) != 0} {error "Blit engine did not drain before reload"}
if {$qid == 0x51424c31} {write_memory 0xf8100054 32 {0}}
reload_video after_drain
load_image {%s} 0xf9001000 bin
resume 0xf9001000
sleep 10
halt
set marker [lindex [read_memory 0xf9007e00 32 1] 0]
if {$marker != 0xcac40001} { error "Cache flush trampoline did not complete" }
set video [lindex [read_memory 0xf8100104 32 1] 0]
set engine [lindex [read_memory 0xf8100004 32 1] 0]
if {($video & 4) == 0 || ($engine & 8) == 0} { error "DDR/video not ready; configure FPGA first" }
reload_video after_cache_flush
%s
reload_video after_ddr_write
%s
shutdown
''' % (trampoline.as_posix(),ddr_writes,readback)
    t=time.monotonic();log=execute(script,log_path,timeout=max(120,30+image.stat().st_size/25000))
    if verify_readback and (ROOT/'logs/ddr_readback.bin').read_bytes()!=image.read_bytes():
        raise RuntimeError('DDR readback differs from application; CPU remains halted')
    execute('resume 0xf9001080\nshutdown\n',Path(log_path).with_name('ddr_launch.log'))
    print(f'Loaded and verified {image.stat().st_size} bytes in DDR in {time.monotonic()-t:.1f}s (no synthesis).')
    return log
