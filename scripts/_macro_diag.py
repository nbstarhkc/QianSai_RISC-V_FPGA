"""v3b 地面宏观调制 FAIL=201 取证：跑 kit 战斗，等 UART 出现 FAIL=，JTAG 转储
CPU 栈/寄存器/队列状态，用 blit.elf 符号表解析调用点。

用法：python scripts/_macro_diag.py [--no-load]   （--no-load 跳过固件重载）
不写 Flash、不综合。UART 落 logs/frames/macro_repro.uart.log。
"""
import re
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, load_ddr

ROOT = Path(__file__).resolve().parent.parent
UART = ROOT / 'logs' / 'frames' / 'macro_repro.uart.log'
STACK = ROOT / 'logs' / 'frames' / 'macro_stack.bin'
ELF = ROOT / 'firmware' / 'build' / 'blit.elf'
NM = r'E:\RISCV\toolchain\bin\riscv32-unknown-elf-nm.exe'


def jtag_dump():
    script = (
        'halt\n sleep 50\n'
        'echo "PC=[capture { reg pc }]"\n'
        'echo "RA=[capture { reg ra }]"\n'
        'echo "SP=[capture { reg sp }]"\n'
        'set q  [lindex [read_memory 0xf8100050 32 1] 0]\n'
        'set st [lindex [read_memory 0xf8100058 32 1] 0]\n'
        'set b4 [lindex [read_memory 0xf81000b4 32 1] 0]\n'
        'set b8 [lindex [read_memory 0xf81000b8 32 1] 0]\n'
        'set c4 [lindex [read_memory 0xf8100064 32 1] 0]\n'
        'set e8 [lindex [read_memory 0xf8100068 32 1] 0]\n'
        'echo "DIAG q=$q st=$st b4=$b4 b8=$b8 c64=$c4 e68=$e8"\n'
        'dump_image {' + str(STACK.as_posix()) + '} 0xF9004000 15872\n'
        'echo "DIAG_END_OK"\n'
        'resume\n')
    for attempt in range(8):
        try:
            log = execute(script, 'logs/frames/macro_dump.log')
        except RuntimeError as e:
            log = str(e)
        if 'DIAG_END_OK' in log and 'SP=' in log:
            return log
        print('dump attempt %d incomplete, retrying' % (attempt + 1), flush=True)
        time.sleep(2.0)
    raise SystemExit('jtag dump failed')


def analyze(log):
    print(log[log.find('PC='):log.find('DIAG_END_OK') + 14])
    regs = {}
    for name in ('PC', 'RA', 'SP'):
        m = re.search(name + r'=.*?0x([0-9a-fA-F]+)', log)
        if m:
            regs[name] = int(m.group(1), 16)
    print('[regs]', {k: hex(v) for k, v in regs.items()}, flush=True)
    data = STACK.read_bytes()
    words = [int.from_bytes(data[i:i + 4], 'little') for i in range(0, len(data), 4)]
    lo = 0x40000000  # text ranges: DDR app 0x00800000..0x00d00000, OCR 0xf9000000..
    cands = []
    for i, w in enumerate(words):
        if (0x00800000 <= w < 0x00d00000) or (0xf9000000 <= w < 0xf9010000):
            cands.append((0xF9004000 + i * 4, w))
    # 符号解析
    syms = []
    try:
        out = subprocess.run([NM, '-n', str(ELF)], capture_output=True, text=True).stdout
        for line in out.splitlines():
            p = line.split()
            if len(p) == 3:
                try:
                    syms.append((int(p[0], 16), p[2]))
                except ValueError:
                    pass
    except FileNotFoundError:
        print('[warn] nm not found; raw addresses only')
    def resolve(addr):
        best = None
        for a, n in syms:
            if a <= addr:
                best = (a, n)
            else:
                break
        return '%s+0x%x' % (best[1], addr - best[0]) if best else '?'
    print('[stack] %d text-range words:' % len(cands), flush=True)
    for addr, w in cands[:60]:
        print('  [0x%08x] 0x%08x  %s' % (addr, w, resolve(w)), flush=True)


def main():
    if '--no-load' not in sys.argv:
        load_ddr(image='firmware/build/blit.bin', base=0x00800000,
                 log_path='logs/frames/macro_repro_load.log')
    import serial
    port = serial.Serial('COM22', 230400, timeout=0.2)
    logf = UART.open('w', encoding='utf-8', errors='replace')

    def read(dur):
        end = time.monotonic() + dur
        text = ''
        while time.monotonic() < end:
            chunk = port.read(16384).decode('ascii', errors='replace')
            if chunk:
                text += chunk
                logf.write(chunk)
                logf.flush()
                sys.stdout.write(chunk)
                sys.stdout.flush()
        return text

    def wait(marker, timeout=30):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += read(0.25)
            if marker in text:
                return text
        raise SystemExit('missing %r ... %r' % (marker, text[-300:]))

    try:
        read(1.0)
        for key in ['q', 's', 'f', 's', 'f', 'q']:
            port.write(key.encode())
            time.sleep(0.7)
            if 'GC hub' in read(0.5):
                break
        time.sleep(1.0)
        read(1.0)
        port.write(b'1')
        wait('GC play kit')
        for _ in range(4):
            port.write(b'f')
            time.sleep(1.2)
            read(0.6)
        port.write(b'g')
        time.sleep(0.5)
        read(0.4)
        port.write(bytes((ord('*'), 1)))
        t0 = time.monotonic()
        failed = False
        while time.monotonic() - t0 < 120:
            text = read(3.0)
            port.write(b'f')
            if 'FAIL=' in text:
                failed = True
                print('\n[!!] FAIL seen after %.1fs' % (time.monotonic() - t0), flush=True)
                break
        port.write(bytes((ord('*'), 0)))
    finally:
        logf.close()
        port.close()
    if not failed:
        print('[note] no FAIL= within 120s window', flush=True)
    time.sleep(1.0)
    log = jtag_dump()
    analyze(log)


if __name__ == '__main__':
    main()
