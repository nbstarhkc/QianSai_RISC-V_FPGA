"""冻结现场自动取证:写路径对账计数器 + 失败描述符定位与移位分析。

对账口径（两侧都只算 B=前端的事务）：
  FE 侧   0x860=cnt_wbeat  0x894=cnt_wlast  0x898=cnt_awh  0x89c=cnt_b
  ARB m侧 0x854=m_wbeat    0x858=m_wlast    0x85c=m_awh   (经 dbg_arb 暴露)
裁决：fe 与 arb 相等而 DDR 内容坏 → 丢弃在 SoC 内部；fe 比 arb 多 → 仲裁器吃拍。
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

SCRIPT = '''
halt
echo "MWB=[read_memory 0xf8100854 32 1]"
echo "MWL=[read_memory 0xf8100858 32 1]"
echo "MAW=[read_memory 0xf810085c 32 1]"
echo "FWB=[read_memory 0xf8100860 32 1]"
echo "FWL=[read_memory 0xf8100894 32 1]"
echo "FAW=[read_memory 0xf8100898 32 1]"
echo "FBH=[read_memory 0xf810089c 32 1]"
echo "QCOMPL=[read_memory 0xf8100064 32 1]"
echo "QERR=[read_memory 0xf8100068 32 1]"
echo "QSTAT=[read_memory 0xf8100058 32 1]"
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
echo "EL=[read_memory 0x00cb0fa0 32 3]"
echo "PROBE=[read_memory 0xf810087c 32 1]"
resume
shutdown
'''

try:
    out = execute(SCRIPT, ROOT / 'logs' / 'verdict.log')
except RuntimeError:
    out = (ROOT / 'logs' / 'verdict.log').read_text(encoding='utf-8', errors='replace')
print(out)


def val(text, key):
    for line in text.splitlines():
        if line.startswith(key + '='):
            rest = line[len(key) + 1:].split(']')[0].strip()
            tok = rest.split(' ')[0]
            try:
                return int(tok, 16)
            except Exception:
                return None
    return None


compl = val(out, 'QCOMPL')
mailbox = val(out, 'MAILBOX')
# dbg 拼接:dbg[6:0]=状态位,dbg[38:7]=m_cnt_wbeat,dbg[70:39]=m_cnt_wlast,dbg[102:71]=m_cnt_awh
# 0x854=dbg[31:0], 0x858=dbg[63:32], 0x85c=dbg[95:64] → 跨字拼接
W0 = val(out, 'MWB') or 0
W1 = val(out, 'MWL') or 0
W2 = val(out, 'MAW') or 0
m_wbeat = ((W1 & 0x7F) << 25) | (W0 >> 7)
m_wlast = ((W2 & 0x7F) << 25) | (W1 >> 7)
m_awh = W2 >> 7
f_wbeat = val(out, 'FWB')
f_wlast = val(out, 'FWL')
f_awh = val(out, 'FAW')
f_bh = val(out, 'FBH')
print(f'对账: beats fe={f_wbeat} m={m_wbeat} | wlast fe={f_wlast} m={m_wlast} | aw fe={f_awh} m={m_awh} | b={f_bh}')
if f_wbeat is not None and m_wbeat != f_wbeat:
    print(f'>>> 仲裁器 m 侧少 {f_wbeat - m_wbeat} 拍 → 仲裁器吃拍!')
elif f_wbeat is not None:
    print('>>> 两侧一致,仲裁器无责;若 DDR 仍坏,丢弃点在 SoC 内部合并器')
if compl is None:
    sys.exit('no QCOMPL')
if mailbox is not None and (mailbox >> 16) == 0xdead:
    slot = (compl - 1) % 2048
    print(f'FAIL code=0x{mailbox:08x} -> failing ring slot = {slot}')
    base = 0xc87880
    addr = base + (slot - 2 if slot >= 2 else 0) * 80
    n = 5
    script = f'''
halt
dump_image logs/verdict_ring.bin {addr} {n * 80}
resume
shutdown
'''
    try:
        execute(script, ROOT / 'logs' / 'verdict_dump.log')
    except RuntimeError:
        pass
    data = (ROOT / 'logs' / 'verdict_ring.bin').read_bytes()
    first = slot - 2 if slot >= 2 else 0
    DMA_BASE, DMA_END = 0x00100000, 0x00800000

    def words(k):
        off = (k - first) * 80
        return [struct.unpack_from('<I', data, off + i * 4)[0] for i in range(20)]

    def check(d):
        op = d[0]
        affine = (op == 4) or ((d[19] >> 31) & 1)
        w, h, ss, ds, src, dst, tex = d[3], d[4], d[5], d[6], d[1], d[2], d[11]
        if not (1 <= op <= 4):
            return f'BAD-OP={op}'
        if not (0 < w <= 2048 and 0 < h <= 2048):
            return 'BAD-DIM'
        dest_end = dst + (h - 1) * ds + w * 4
        if not (DMA_BASE <= dst and dest_end <= DMA_END and dst % 4 == 0 and ds % 4 == 0 and ds >= w * 4):
            return 'BAD-DST'
        texok = 1 <= (tex & 0xffff) <= 64 and 1 <= (tex >> 16) <= 64
        if affine and not texok:
            return 'BAD-TEX'
        return 'ok'

    for k in range(first, first + n):
        d = words(k)
        tag = ' '.join(f'{i}:0x{w:08x}' for i, w in enumerate(d) if w)
        print(f'slot {k}: {tag} -> {check(d)}')
    # 移位比对：bad 与相邻槽的 beat 错位
    bad = words(compl - 1 if (compl - 1) % 2048 == slot else slot)
    for k in range(first, first + n):
        if k == slot:
            continue
        ref = words(k)
        for s in range(-5, 6):
            m = sum(1 for i in range(20) if 0 <= i + s < 20 and bad[i] == ref[i + s] and bad[i])
            if m >= 5:
                print(f'shift: slot{slot}[i] == slot{k}[i+{s}] for {m} words')
