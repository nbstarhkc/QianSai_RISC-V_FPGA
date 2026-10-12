"""v3c 地面宏观调制板测：kit 战斗抓帧 + UART 报告留档。

用法：python scripts/_macro_verify.py [--no-load]
UART 落 logs/frames/macro_verify.uart.log；抓帧 logs/frames/macro_v3c_{A,B}.bgra。
不写 Flash、不综合。"""
import re
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, load_ddr

ROOT = Path(__file__).resolve().parent.parent
UART = ROOT / 'logs' / 'frames' / 'macro_verify.uart.log'


def capture(name):
    out = ROOT / 'logs' / 'frames' / (name + '.bgra')
    if out.exists():
        out.unlink()
    script = ('halt\n sleep 50\n'
              'set front [lindex [read_memory 0xf8100110 32 1] 0]\n'
              'echo "FRONT=$front"\n'
              'dump_image {' + str(out.as_posix()) + '} $front 921600\n'
              'echo "CAP_OK"\n'
              'resume\n')
    for attempt in range(8):
        try:
            log = execute(script, 'logs/frames/' + name + '.log')
        except RuntimeError as e:
            log = str(e)
        if 'CAP_OK' in log:
            m = re.search(r'FRONT=(0x[0-9a-fA-F]+)', log)
            print('[capture] %s front=%s attempt=%d' % (
                name, m.group(1) if m else '?', attempt + 1), flush=True)
            return
        print('capture attempt %d incomplete, retrying' % (attempt + 1), flush=True)
        time.sleep(2.0)
    raise SystemExit('capture failed: ' + name)


def main():
    if '--no-load' not in sys.argv:
        load_ddr(image='firmware/build/blit.bin', base=0x00800000,
                 log_path='logs/frames/macro_verify_load.log')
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
        text = ''
        t0 = time.monotonic()
        while time.monotonic() - t0 < 45:
            text += read(3.0)
            port.write(b'f')
        port.write(bytes((ord('*'), 0)))
        time.sleep(0.5)
        text += read(0.5)
    finally:
        logf.close()
        port.close()
    if 'FAIL=' in text:
        print('[!!] FAIL seen in UART', flush=True)
    fps = re.findall(r'fps=([0-9]+)', text)
    eng = re.findall(r'\beng=([0-9a-f]+)', text)
    cpf = re.findall(r'cpf=([0-9a-f]+)', text)
    print('[reports] fps tail=%s' % fps[-8:], flush=True)
    print('[reports] eng tail=%s' % eng[-8:], flush=True)
    print('[reports] cpf tail=%s' % cpf[-8:], flush=True)
    capture('macro_v3c_A')
    time.sleep(2.0)
    capture('macro_v3c_B')


if __name__ == '__main__':
    main()
