#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.4: 修 fail(8) —— 弹移除时未清 QSCR 上下文。

根因（强嫌疑）：foe_remove_forced / 世界重置清 g_cmd_used 但**不清
qscr_ctx_used** → 弹死后槽复用，新弹带着旧 ctx → VM 与 QSCR **双重驱动**
同一颗弹 → 建弹翻倍 → 渲染命令环反压 → fail(8)（ring-slot 超时）。

修法：所有清 g_cmd_used 的地方同步清 qscr_ctx_used（foe_remove_forced、
世界重置 405、以及 938 的 BAD Cmd.count 分支）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()

# 1) foe_remove_forced
a = """void foe_remove_forced(Foe* fe)
{
    foe_mark(fe, NOT_EXIST);
    g_cmd_used[foe_index_of(fe)] = 0;
}"""
b = """void foe_remove_forced(Foe* fe)
{
    int fi = foe_index_of(fe);
    extern void qscr_ctx_clear(uint32_t);
    foe_mark(fe, NOT_EXIST);
    g_cmd_used[fi] = 0;
    qscr_ctx_clear((uint32_t)fi);   /* QSCR 上下文同步清（否则槽复用后双重驱动） */
}"""
assert a in s, 'remove_forced'
s = s.replace(a, b, 1)

# 2) 世界重置（405 附近）
a = "        foes[i].spc = NOT_EXIST; foe_live_flag[i] = 0; g_cmd_used[i] = 0;"
b = """        foes[i].spc = NOT_EXIST; foe_live_flag[i] = 0; g_cmd_used[i] = 0;
        {   extern void qscr_ctx_clear(uint32_t);
            qscr_ctx_clear((uint32_t)i); }"""
assert a in s, 'world reset'
s = s.replace(a, b, 1)

# 3) BAD Cmd.count 分支
a = """                g_cmd_used[i] = 0;
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
                continue;"""
b = """                g_cmd_used[i] = 0;
                {   extern void qscr_ctx_clear(uint32_t);
                    qscr_ctx_clear((uint32_t)i); }
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
                continue;"""
assert a in s, 'bad count'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')
print('ALL DONE')
