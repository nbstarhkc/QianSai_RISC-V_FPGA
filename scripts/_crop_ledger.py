"""crop 后重拆账：冻结 demo B@384 上采样 kit 报告 + [RREV1 shad]/[RREV2 body] 窗口。

用法：python scripts/_crop_ledger.py [秒数]（默认 40s）
输出：logs/audit/crop20260929/ledger_uart.log（喂 stream/scripts/rrev_analyze.py）。
不写 Flash、不综合；结束回大厅。
"""
import re
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'logs' / 'audit' / 'crop20260929' / 'ledger_uart.log'


def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 40.0
    mode = sys.argv[2] if len(sys.argv) > 2 else 'cpu'
    out = {'cpu': OUT, 'op9': OUT.with_name('ledger_op9_uart.log'),
           'ab': OUT.with_name('ledger_ab_uart.log'),
           'eager': OUT.with_name('ledger_eager_uart.log')}[mode]
    port = serial.Serial(sys.argv[3] if len(sys.argv) > 3 else 'COM22', 230400, timeout=0.2)
    log = out.open('w', encoding='utf-8')

    def read(dur):
        end = time.monotonic() + dur
        text = ''
        while time.monotonic() < end:
            chunk = port.read(16384).decode('ascii', errors='replace')
            if chunk:
                text += chunk
                log.write(chunk)
                sys.stdout.write(chunk)
                sys.stdout.flush()
        log.flush()
        return text

    def fields(text, key):
        return [int(v, 16) for v in re.findall(r'\b' + key + r'=([0-9a-fA-F]{8})', text)]

    def wait(marker, timeout=25):
        end = time.monotonic() + timeout
        text = ''
        while time.monotonic() < end:
            text += read(0.25)
            if marker in text:
                return text
        raise SystemExit('missing %r' % marker)

    try:
        read(0.5)
        port.write(b'1')
        wait('GC play kit')
        for _ in range(3):
            port.write(b'f')
            read(0.7)
        port.write(b'b')
        read(2.0)
        if mode in ('op9', 'ab'):
            port.write(b'2')            # g_sp_kit ^=1 → op9 批喂路径
            read(1.5)
        if mode == 'eager':
            # 两窗分文件：默认 bg_eager=1（flag14）→ '4' 关 → 对比
            t = read(seconds)
            print('\n[eager-on] wbody=%s eng=%s arok=%s' % (
                fields(t, 'wbody')[-3:], fields(t, 'eng')[-3:],
                [int(v) for v in __import__('re').findall(r'arok=([0-9a-f]{8})', t)][-3:]), flush=True)
            (out.parent / 'ledger_eager_on_uart.log').write_text(t, encoding='utf-8')
            port.write(b'4')
            read(1.5)
            t = read(seconds)
            print('[eager-off] wbody=%s eng=%s arok=%s' % (
                fields(t, 'wbody')[-3:], fields(t, 'eng')[-3:],
                [int(v) for v in __import__('re').findall(r'arok=([0-9a-f]{8})', t)][-3:]), flush=True)
            (out.parent / 'ledger_eager_off_uart.log').write_text(t, encoding='utf-8')
            port.write(b'4')            # 还原 eager
            read(0.6)
            print('\n[ledger] wrote ledger_eager_{on,off}_uart.log', flush=True)
        else:
            t = read(seconds)
            print('\n[ledger] enemies=%s wbody=%s eng=%s' % (
                fields(t, 'enemies')[-2:], fields(t, 'wbody')[-4:], fields(t, 'eng')[-4:]), flush=True)
            print('[ledger] rrev1 lines=%d rrev2 lines=%d' % (
                t.count('[RREV1'), t.count('[RREV2')), flush=True)
            if mode == 'ab':
                port.write(b'3')        # g_sp_full ^=1 → 全纹理盒（crop 前行为）
                read(1.5)
                t = read(seconds)
                print('[ledger-fullbox] wbody=%s eng=%s' % (
                    fields(t, 'wbody')[-4:], fields(t, 'eng')[-4:]), flush=True)
                print('[ledger-fullbox] rrev1=%d rrev2=%d' % (
                    t.count('[RREV1'), t.count('[RREV2')), flush=True)
                port.write(b'3')        # 还原 crop 盒
                read(0.6)
            if mode in ('op9', 'ab'):
                port.write(b'2')        # 还原 g_sp_kit=0
                read(0.6)
        port.write(b'r')
        read(1.0)
        back = {4: 'q', 7: 'sf', 0: 'q', 5: 'f', 6: 'f', 8: 'f', 9: 'f', 10: 'sf'}
        for _ in range(12):
            text = read(1.0)
            if 'GC hub' in text:
                break
            scenes = fields(text, 'scene')
            if scenes:
                for key in back.get(scenes[-1], 'q'):
                    port.write(key.encode())
                    if 'GC hub' in read(0.6):
                        break
    finally:
        log.close()
        port.close()
    print('\n[ledger] wrote', out, flush=True)


if __name__ == '__main__':
    main()
