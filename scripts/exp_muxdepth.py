"""exp_muxdepth — mux 池深运行时探针板测（depth-probe 实验支路）。

前提：实验 bit 已上板（rtl/axi_read_mux DEPTH_MAX=8 + perf_monitor 0xF0 槽 +
w2 顶层池满事件 ev14/ev15）。固件零改动：depth 档位与事件经 JTAG halt 读写。

流程：进 kit 冻结 B@384 场景（'1'→'f'×3→'b'）→ '2' 开 op9 → depth 档
[4,6,8,4] 每档 JTAG 写 0xF81002F0 + 双快照（EV14=池满拒绝、EV15=池满拍、
elapsed），档内 UART 采 RREV1/2 报告窗口 → 汇总 JSON → 退出回大厅。

用法：python scripts/exp_muxdepth.py [每档秒数=25]
判读：
  * depth=4 基线两段应一致（写入路径 + 默认行为自校验）；
  * 档间 wbody/eng/rwait 变化 = 池加深收益；
  * EV15 高企 + depth=8 时 EV14≈EV15 → 池长满、下游（DDR 控制器）吃得下，
    rwait 仍不降则瓶颈在别处；
  * p20(0xF8100250 事件20 soc_ar_wait) 若非零 → 下游口开始拒绝。
不写 Flash、不 commit。
"""
import json
import re
import sys
import time
from pathlib import Path

import serial

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

ROOT = Path(__file__).resolve().parent.parent
OUTDIR = ROOT / 'logs' / 'exp_muxdepth'
PERF = 0xF8100200
DEPTH_REG = 0xF81002F0
ADDR = {
    'depth': DEPTH_REG,
    'elapsed': PERF + 0x08,
    'ev14': PERF + 0x10 + 4 * 14,
    'ev15': PERF + 0x10 + 4 * 15,
    'ev20': PERF + 0x10 + 4 * 20,   # soc_ar_wait: shared AR rejected downstream
    'ev21': PERF + 0x10 + 4 * 21,   # shared_read_gap companion
}


def jtag_depth_and_snap(depth=None):
    """halt 后（execute 自带）写 depth（可 None=只读）、读回+快照，返回 dict。"""
    parts = []
    if depth is not None:
        parts.append('write_memory 0x%08x 32 {%d}' % (DEPTH_REG, depth))
    read_lines = ' '.join(
        'set %s [lindex [read_memory 0x%08x 32 1] 0]; echo "%s=[format 0x%%08x $%s]";'
        % (k, a, k, k) for k, a in ADDR.items())
    script = '\n'.join(parts) + '\n' + read_lines + '\nresume\n'
    try:
        log = execute(script, str(OUTDIR / 'jtag.log'))
    except RuntimeError:
        # OpenOCD exits with a spurious "Error: error during select" after the
        # resume; the echoes land in the log before that. Data completeness is
        # checked below, so the noise is harmless.
        log = (OUTDIR / 'jtag.log').read_text(encoding='utf-8', errors='replace')
    out = {}
    for k in ADDR:
        m = re.search(k + r'=(0x[0-9a-fA-F]{8})', log)
        if not m:
            raise SystemExit('JTAG missing %s:\n%s' % (k, log[-2000:]))
        out[k] = int(m.group(1), 16)
    if depth is not None and out['depth'] != depth:
        raise SystemExit('depth readback %x != %x' % (out['depth'], depth))
    return out


def main():
    seconds = float(sys.argv[1]) if len(sys.argv) > 1 else 25.0
    comport = sys.argv[2] if len(sys.argv) > 2 else 'COM22'
    OUTDIR.mkdir(parents=True, exist_ok=True)
    port = serial.Serial(comport, 230400, timeout=0.2)
    log = (OUTDIR / 'uart.log').open('w', encoding='utf-8')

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

    try:
        read(0.5)
        port.write(b'1')
        end = time.monotonic() + 25
        while 'GC play kit' not in read(0.25) and time.monotonic() < end:
            pass
        for _ in range(3):
            port.write(b'f')
            read(0.7)
        port.write(b'b')
        read(2.0)
        port.write(b'2')            # g_sp_kit ^=1 → op9 批喂路径（RREV 窗口活跃）
        read(1.5)

        steps = [4, 6, 8, 4]
        results = []
        for depth in steps:
            snap_a = jtag_depth_and_snap(depth)
            text = read(seconds)
            snap_b = jtag_depth_and_snap(None)
            row = {
                'depth': depth,
                'wall_us': (snap_b['elapsed'] - snap_a['elapsed']) & 0xFFFFFFFF,
                'pool_full_reject': (snap_b['ev14'] - snap_a['ev14']) & 0xFFFFFFFF,
                'pool_full': (snap_b['ev15'] - snap_a['ev15']) & 0xFFFFFFFF,
                'soc_ar_wait': (snap_b['ev20'] - snap_a['ev20']) & 0xFFFFFFFF,
                'eng': fields(text, 'eng')[-4:],
                'wbody': fields(text, 'wbody')[-4:],
                'rwait': fields(text, 'rwait')[-6:],
                'sfeed': fields(text, 'sfeed')[-6:],
                'busy': fields(text, 'busy')[-6:],
            }
            print('\n[depth=%d] wall_us=%s pool_full_reject=%s pool_full=%s '
                  'soc_ar_wait=%s\n         wbody=%s eng=%s rwait(last3)=%s' % (
                      depth, row['wall_us'], row['pool_full_reject'], row['pool_full'],
                      row['soc_ar_wait'], row['wbody'][-2:], row['eng'][-2:],
                      row['rwait'][-3:]), flush=True)
            results.append(row)

        (OUTDIR / 'result.json').write_text(
            json.dumps(results, indent=2) + '\n', encoding='utf-8')

        port.write(b'2')            # 还原 g_sp_kit=0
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
    print('\n[exp_muxdepth] wrote', OUTDIR / 'result.json', flush=True)


if __name__ == '__main__':
    main()
