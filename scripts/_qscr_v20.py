#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.0: 修崩溃真凶——QSCR 弹的 runner 未初始化。

根因（与 mcause=1 取指失败完全吻合）：fx_eval 会调
`im->runner->get_rand(im->runner)` / `get_rank`。runner 的 callback vtable
由 `runner_setup(idx)` 安装，而它**只在 VM 路径被调用** —— QSCR 建的弹从未
调用 → vtable 全 NULL → 调 NULL 函数指针 → 跳转非法地址 → 取指失败。

空闲不崩、压测崩：只有发射/求值公式（rand/rank）时才走到那里。

修法：
1. foe_sim.c: 暴露 runner_setup 为公开包装 qscr_runner_setup(idx)。
2. bml_vm.c: Q_FIRE 挂 ctx 前调用它（每个 QSCR 弹都要有 runner）。
3. foe_sim.c 的 boss qscr 分支也调用（foe_sim 内部可直接调 runner_setup）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- foe_sim.c ----------
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()

# 1) 公开包装（放在 qscr_add_foe_normal 旁边）
a = """Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color)
{
    g_last_spawned = 0;
    add_foe_normal(parent, d, spd, color);
    return g_last_spawned;
}"""
b = """Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color)
{
    g_last_spawned = 0;
    add_foe_normal(parent, d, spd, color);
    return g_last_spawned;
}

/* QSCR 弹的 runner vtable 安装（VM 路径在 runner_setup 里做，QSCR 也必须做——
 * 否则 fx_eval 调 im->runner->get_rand = NULL → 取指失败崩溃）。 */
void qscr_runner_setup(int idx) { runner_setup(idx); }"""
assert a in s, 'runner wrapper'
s = s.replace(a, b, 1)

# 2) boss 的 qscr 分支也要装 runner
a = """            if (g_use_qscr && barrage < 160 && g_qscr_ok[barrage]) {
                qscr_ctx_init((uint32_t)idx, (uint32_t)barrage);
                foe_mark(fe, BATTERY);
                return fe;
            }"""
b = """            if (g_use_qscr && barrage < 160 && g_qscr_ok[barrage]) {
                runner_setup(idx);                 /* QSCR 也要 runner vtable */
                qscr_ctx_init((uint32_t)idx, (uint32_t)barrage);
                foe_mark(fe, BATTERY);
                return fe;
            }"""
assert a in s, 'boss runner'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')

# ---------- bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

a = "extern Foe* qscr_add_foe_normal(Foe* fe, int dir_unit, int spd_int, uint32_t color);"
b = """extern Foe* qscr_add_foe_normal(Foe* fe, int dir_unit, int spd_int, uint32_t color);
extern void qscr_runner_setup(int idx);   /* QSCR 弹的 runner vtable 安装 */"""
assert a in s, 'extern runner'
s = s.replace(a, b, 1)

a = """            {
                uint32_t ni = foe_index_of(nfe);
                if ((int)nfe->barrage != (int)c->prog) {"""
b = """            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);        /* vtable：fx_eval 的 rand/rank 依赖 */
                if ((int)nfe->barrage != (int)c->prog) {"""
assert a in s, 'fire runner call'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE')
