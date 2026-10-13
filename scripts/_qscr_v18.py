#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v1.8: 修压测崩溃——建弹语义错误。

根因：add_foe_normal_inner(parent, ...) 的第一参数是**发射源**，内部自己
foe_get_next() 分配新弹。QSCR 旧代码先预取一个空槽当 parent 传进去 →
copy_spawn 从零初始化空槽复制 → 垃圾弹（barrage/x/y 全废）→ 崩溃。

修复：
1. foe_sim.c: 记录最后创建的新弹 g_last_spawned（morph/simple 两分支都设），
   qscr_add_foe_normal 返回它。
2. bml_vm.c Q_FIRE/Q_FIREF: 不再预取槽，直接以当前弹 fe 为 parent 建弹，
   用返回值给新弹挂 ctx；补 fireCnt++（原版 cb_create_simple 行为）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- foe_sim.c ----------
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()

# 1) 声明 g_last_spawned 与返回型包装
a = "static void add_foe_normal(Foe* parent, int d, int spd, int color);\nvoid qscr_add_foe_normal(Foe* parent, int d, int spd, int color);   /* QSCR 建弹入口 */"
b = """static void add_foe_normal(Foe* parent, int d, int spd, int color);
/* QSCR 建弹入口：返回**新建的弹**（parent 是发射源；add_foe_normal_inner
 * 内部自行 foe_get_next 分配。QSCR 曾把预取槽当 parent 传 → 垃圾弹崩溃）。 */
Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color);
static Foe* g_last_spawned;"""
assert a in s, 'decl'
s = s.replace(a, b, 1)

# 2) morph 分支：记录新弹
a = """            fe = foe_get_next();
            g_sp_t_alloc += FOE_PROF_TICK() - ta;
            if (!fe) return;
            ta = FOE_PROF_TICK();
            copy_spawn(fe, parent, d, spd, color);
            g_sp_t_copy += FOE_PROF_TICK() - ta;
        }
        g_sp_n_morph++;"""
b = """            fe = foe_get_next();
            g_sp_t_alloc += FOE_PROF_TICK() - ta;
            if (!fe) return;
            g_last_spawned = fe;
            ta = FOE_PROF_TICK();
            copy_spawn(fe, parent, d, spd, color);
            g_sp_t_copy += FOE_PROF_TICK() - ta;
        }
        g_sp_n_morph++;"""
assert a in s, 'morph spawn'
s = s.replace(a, b, 1)

# 3) simple 分支：记录新弹
a = """    {   uint32_t ta = FOE_PROF_TICK();
        fe = foe_get_next();
        g_sp_t_alloc += FOE_PROF_TICK() - ta;
        if (!fe) return;
        ta = FOE_PROF_TICK();
        copy_spawn(fe, parent, d, spd, color);
        g_sp_t_copy += FOE_PROF_TICK() - ta;
    }
    g_sp_n_simple++;"""
b = """    {   uint32_t ta = FOE_PROF_TICK();
        fe = foe_get_next();
        g_sp_t_alloc += FOE_PROF_TICK() - ta;
        if (!fe) return;
        g_last_spawned = fe;
        ta = FOE_PROF_TICK();
        copy_spawn(fe, parent, d, spd, color);
        g_sp_t_copy += FOE_PROF_TICK() - ta;
    }
    g_sp_n_simple++;"""
assert a in s, 'simple spawn'
s = s.replace(a, b, 1)

# 4) 包装定义改为返回
a = """void qscr_add_foe_normal(Foe* parent, int d, int spd, int color)
{
    add_foe_normal(parent, d, spd, color);
}"""
b = """Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color)
{
    g_last_spawned = 0;
    add_foe_normal(parent, d, spd, color);
    return g_last_spawned;
}"""
assert a in s, 'wrapper'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')

# ---------- bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

a = "extern void qscr_add_foe_normal(Foe* fe, int dir_unit, int spd_int, uint32_t color);"
b = "extern Foe* qscr_add_foe_normal(Foe* fe, int dir_unit, int spd_int, uint32_t color);"
assert a in s, 'extern'
s = s.replace(a, b, 1)

a = """            nfe = foe_get_next();
            if (!nfe) return;
            qscr_add_foe_normal(nfe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            if (entry != 0xFFFFu && entry < g_qscr_used) {"""
b = """            /* parent = 当前弹 fe；qscr_add_foe_normal 返回真实新弹（内部
             * 自行分配槽——不能预取！曾因此从空槽复制出垃圾弹而崩溃）。 */
            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;                 /* 原版 cb_create_simple 行为 */
            if (!nfe) return;
            if (entry != 0xFFFFu && entry < g_qscr_used) {"""
assert a in s, 'fire exec'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE')
