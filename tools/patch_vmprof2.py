# -*- coding: utf-8 -*-
"""补上 lin_get / bml_number 的调用计数，并把 bml_vm.c 里的计数变量改成 extern
（定义只在 frame_sim.c，避免 multiple definition）。CRLF 感知。"""
import io

CRL = chr(13) + chr(10)
p = 'sim/bml_vm.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'


def ins_after(sig, text, label):
    """在 sig 之后的第一个 '{' 之后插入一行（保持缩进 4 空格）。"""
    global s
    i = s.find(sig)
    if i < 0:
        print('  MISS:', label)
        return
    j = s.find('{', i)
    if j < 0:
        print('  MISS(brace):', label)
        return
    add = CR + '    ' + text
    s = s[:j + 1] + add + s[j + 1:]
    print('  ok:', label)


old = "uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;"
new = "extern uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;"
if old in s:
    s = s.replace(old, new, 1)
    print('  ok: 定义改 extern')
else:
    print('  （定义已是 extern 或未找到）')

if 'PCNT(lin)' not in s:
    ins_after('static fix_t lin_get(', 'PCNT(lin);', 'lin_get 计数')
if 'PCNT(num)' not in s:
    ins_after('static fix_t bml_number(', 'PCNT(num);', 'bml_number 计数')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
