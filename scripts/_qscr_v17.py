#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v1.7: 池越界修复。

板上事故：mcause=1 (instruction access fault)、mepc=trap 地址 = 内存被写坏。
根因怀疑：g_qscr_pool[24576] 越界（6 程序累计接近上限；action/repeat 分支
的递归调用缺边界检查，只有 fire/wait 查了）。

修复：
1. 池 24576 -> 65536（DDR 充裕）
2. qscr_compile_node 入口统一检查（剩余 < 64 B 直接失败，不越界）
3. qscr_compile_program 编译前检查池剩余 < 8 KB 直接拒绝（留足余量）
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 1) 池加大
a = "static uint8_t  g_qscr_pool[24576] __attribute__((aligned(8)));"
b = "static uint8_t  g_qscr_pool[65536] __attribute__((aligned(8)));"
assert a in s, 'pool decl'
s = s.replace(a, b, 1)

# 2) 入口统一检查
a = """    const BmlNode* n;
    uint32_t k;
    if (node == BML_NULL || node >= p->hdr->nodeCount) return 0;
    n = &p->nodes[node];
    switch (n->name) {"""
b = """    const BmlNode* n;
    uint32_t k;
    if (node == BML_NULL || node >= p->hdr->nodeCount) return 0;
    if (end - w < 64) { g_qscr_fr[10]++; return 0; }   /* 统一空间守卫 */
    n = &p->nodes[node];
    switch (n->name) {"""
assert a in s, 'node entry'
s = s.replace(a, b, 1)

# 3) 程序级预检
a = """    if (p->hdr->topCount != 1) { g_qscr_n_fail++; g_qscr_fr[8]++; return 0; }
    tn = &p->nodes[p->topActions[0]];
    if (tn->name != BML_N_action) { g_qscr_n_fail++; g_qscr_fr[9]++; return 0; }"""
b = """    if (p->hdr->topCount != 1) { g_qscr_n_fail++; g_qscr_fr[8]++; return 0; }
    if (sizeof(g_qscr_pool) - g_qscr_used < 8192u) { g_qscr_n_fail++; g_qscr_fr[11]++; return 0; }
    tn = &p->nodes[p->topActions[0]];
    if (tn->name != BML_N_action) { g_qscr_n_fail++; g_qscr_fr[9]++; return 0; }"""
assert a in s, 'program precheck'
s = s.replace(a, b, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('pool guard ok')

# 4) 打印加 fr[10]/fr[11]
p = ROOT + r'\rr_port.c'
s = io.open(p, encoding='utf-8').read()
a = """                rr_printf("[rr] use_qscr=%d compiled=%u fail=%u fr=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\\n",
                  g_use_qscr,g_qscr_n_ok,g_qscr_n_fail,
                  g_qscr_fr[0],g_qscr_fr[1],g_qscr_fr[2],g_qscr_fr[3],g_qscr_fr[4],
                  g_qscr_fr[5],g_qscr_fr[6],g_qscr_fr[7],g_qscr_fr[8],g_qscr_fr[9]); } break;"""
b = """                rr_printf("[rr] use_qscr=%d compiled=%u fail=%u pool=%u fr=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\\n",
                  g_use_qscr,g_qscr_n_ok,g_qscr_n_fail,(unsigned)g_qscr_used,
                  g_qscr_fr[0],g_qscr_fr[1],g_qscr_fr[2],g_qscr_fr[3],g_qscr_fr[4],
                  g_qscr_fr[5],g_qscr_fr[6],g_qscr_fr[7],g_qscr_fr[8],g_qscr_fr[9],
                  g_qscr_fr[10],g_qscr_fr[11]); } break;"""
assert a in s, 'print fr'
s = s.replace(a, b, 1)
a = "extern uint32_t g_qscr_fr[12];"
b = "extern uint32_t g_qscr_fr[12]; extern uint32_t g_qscr_used;"
assert a in s, 'extern used'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('print ok')
print('ALL DONE')
