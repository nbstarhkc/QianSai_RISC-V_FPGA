#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""第二期接入：QSC1 流加载 + 弹执行接入（CPU 侧）。

设计：
  - qsc1_load_all()：把 44 个可转程序的 QSC1 流写入 FPGA 流 RAM（1024 word），
    记录每程序的 base 偏移（g_qsc1_base[prog]）。
  - qsc1_ctx_attach(foe_idx, prog)：给弹挂 QSC1 上下文（base + pc=0 + actturn）。
  - qsc1_run_bullet(foe_idx, fe, p, r, cur_turn)：一步执行（写 ctx → STEP →
    处理事件 → 读回 ctx）。事件回调：FIRE 建弹 / change* 调 bml_run_change_*。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

CODE = r'''

/* ================================================================
 * 第二期接入：QSC1 流加载 + 弹执行（HANDOFF (三十九)）
 * FPGA 流 RAM 1024 word，容纳全部可转程序；弹只需设 base + pc + actturn。
 * 事件回调把 FIRE/change* 交回 CPU（求值 + 建弹/设 ramp）。
 * ================================================================ */
static uint16_t g_qsc1_base[QSCR_MAX_PROGRAMS];   /* 每程序在 FPGA 流 RAM 的基址 */
static uint8_t  g_qsc1_okp[QSCR_MAX_PROGRAMS];    /* 1 = 该程序可走硬件 */
uint32_t g_qsc1_n_loaded;

/* 把可转程序的流写进 FPGA（在全部弹幕加载完之后调用一次）。 */
void qsc1_load_all(void)
{
    static uint32_t outbuf[256];
    uint32_t prog, wr = 0, n;
    if (!qsc1_present()) return;
    QSC1(0x08) = 0u;                       /* 写地址 = 0 */
    for (prog = 0; prog < QSCR_MAX_PROGRAMS; prog++) {
        if (!g_qscr_prog_ok(prog)) continue;
        n = qscr_to_qsc1(0, prog, outbuf, 256u);   /* p 传 0：流已编译好，转换不再需要 parser */
        if (!n) continue;
        if (wr + n > 1024u) break;         /* 流 RAM 满 */
        g_qsc1_base[prog] = (uint16_t)wr;
        g_qsc1_okp[prog] = 1;
        {   uint32_t i;
            for (i = 0; i < n; i++) QSC1(0x0c) = outbuf[i];
        }
        wr += n;
        g_qsc1_n_loaded++;
    }
    rr_printf("[rr] qsc1 loaded=%u words=%u\n", g_qsc1_n_loaded, wr);
}

int qsc1_prog_hw(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? (int)g_qsc1_okp[prog] : 0;
}
'''

s += CODE
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('qsc1 loader appended')
