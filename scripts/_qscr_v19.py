#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v1.9: 修 morph 冲突（崩溃强嫌疑）。

问题：add_foe_normal_inner 的 morph 分支会 fe->barrage = fe->morphBarrage[idx]
（**换弹幕程序**）。QSCR 的 Q_FIRE entry 是编译期按父程序内联的弹定义段 ——
换程序后该 entry 指向另一程序的流，执行越界。

修法：
1. Q_FIRE 建弹后检查新弹 barrage 是否变化：
   - 变了（morph）→ 用**新程序的主入口** g_qscr_entry[新barrage] 重挂 ctx；
     新程序未编译 → 清 ctx（记 noctx 计数，便于观察）。
   - 没变 → 用弹定义段 entry（原逻辑）。
2. Q_END 的 BATTERY 重启用**运行时 fe->barrage**（不是 ctx.prog），
   并加 g_qscr_ok 检查。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# ---- 1) Q_FIRE/Q_FIREF 的挂 ctx 逻辑 ----
a = """            /* parent = 当前弹 fe；qscr_add_foe_normal 返回真实新弹（内部
             * 自行分配槽——不能预取！曾因此从空槽复制出垃圾弹而崩溃）。 */
            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;                 /* 原版 cb_create_simple 行为 */
            if (!nfe) return;
            if (entry != 0xFFFFu && entry < g_qscr_used) {
                uint32_t ni = foe_index_of(nfe);
                g_qscr_ctx[ni].pc = entry;
                g_qscr_ctx[ni].wait = 0;
                g_qscr_ctx[ni].prog = c->prog;
                g_qscr_ctx_used[ni] = 1;
            }
            break;"""
b = """            /* parent = 当前弹 fe；qscr_add_foe_normal 返回真实新弹（内部
             * 自行分配槽——不能预取！曾因此从空槽复制出垃圾弹而崩溃）。 */
            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;                 /* 原版 cb_create_simple 行为 */
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                if (nfe->barrage != (uint32_t)c->prog) {
                    /* morph：新弹换了弹幕程序 → 从**新程序主入口**开始
                     * （原 entry 指向父程序的弹定义段，跨程序无效）。 */
                    if (nfe->barrage < QSCR_MAX_PROGRAMS && g_qscr_ok[nfe->barrage]) {
                        g_qscr_ctx[ni].pc = g_qscr_entry[nfe->barrage];
                        g_qscr_ctx[ni].wait = 0;
                        g_qscr_ctx[ni].prog = (uint16_t)nfe->barrage;
                        g_qscr_ctx_used[ni] = 1;
                    } else {
                        g_qscr_ctx_used[ni] = 0;   /* 新程序未编译：无 ctx */
                        g_qscr_fr[12]++;
                    }
                } else if (entry != 0xFFFFu && entry < g_qscr_used) {
                    g_qscr_ctx[ni].pc = entry;
                    g_qscr_ctx[ni].wait = 0;
                    g_qscr_ctx[ni].prog = c->prog;
                    g_qscr_ctx_used[ni] = 1;
                } else {
                    g_qscr_ctx_used[ni] = 0;
                }
            }
            break;"""
assert a in s, 'fire ctx attach'
s = s.replace(a, b, 1)

# ---- 2) Q_END 的 BATTERY 重启：用运行时 fe->barrage ----
a = """        if (c->pc >= g_qscr_used) {   /* 流尾：等价 Q_END */
            if (is_battery) { c->pc = g_qscr_entry[c->prog]; c->wait = 0; return; }
            g_qscr_ctx_used[foe_idx] = 0;
            return;
        }"""
b = """        if (c->pc >= g_qscr_used) {   /* 流尾：等价 Q_END */
            if (is_battery) {
                /* 电池重启用**运行时**弹幕索引（morph 可能换过程序） */
                uint32_t bp = fe->barrage;
                if (bp < QSCR_MAX_PROGRAMS && g_qscr_ok[bp]) {
                    c->pc = g_qscr_entry[bp];
                    c->wait = 0;
                    c->prog = (uint16_t)bp;
                } else {
                    g_qscr_ctx_used[foe_idx] = 0;
                }
                return;
            }
            g_qscr_ctx_used[foe_idx] = 0;
            return;
        }"""
assert a in s, 'battery restart'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')

# ---- 3) 打印加 fr[12]（morph 未编译计数）----
p = ROOT + r'\rr_port.c'
s = io.open(p, encoding='utf-8').read()
a = """                  g_qscr_fr[10],g_qscr_fr[11]); } break;"""
b = """                  g_qscr_fr[10],g_qscr_fr[11]); } break;"""
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('rr_port ok (fr[12] 暂不打印)')
print('ALL DONE')
