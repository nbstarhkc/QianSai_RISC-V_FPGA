#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.5: Q_FIREV 按 bullet 定义分流（simple vs active）—— 行为对齐①。

VM 的 bml_run_bullet 分两种：
  - bullet 定义**无** action/actionRef → create_simple_bullet → add_foe_normal
    （有 morph 分支、spc=BULLET、不设 shapeType）
  - **有** → create_bullet(BmlState) → add_foe_active
    （无 morph 分支、spc=ACTIVE_BULLET、设 shapeType + foe_sync_appearance）

QSCR 首版一律走 normal → 有 action 的弹走错分支（morph 误判 + shapeType 错）。

修法：
1. foe_sim.c 加 qscr_add_foe_active（复刻 active 语义，**跳过 VM 建立**——
   QSCR 挂自己的 ctx）。
2. Q_FIREV 编码加 has_action 标志（编译期判定 bullet 定义）。
3. 执行器按标志选建弹函数。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) foe_sim.c: qscr_add_foe_active ----------
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()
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

/* QSCR 的 active 建弹：复刻 add_foe_active_inner 的**外观/类型语义**，但跳过
 * VM 建立（g_cmd/bml_impl_init）——QSCR 挂自己的 ctx。
 * 差异要点（与 normal 路径）：无 morph 分支、spc=ACTIVE_BULLET、
 * shapeType=(morphCnt>0?0:1)、foe_sync_appearance。 */
Foe* qscr_add_foe_active(Foe* parent, int d, int spd, int color)
{
    Foe* fe;
    int idx;
    g_c_create++;
    fe = foe_get_next();
    if (!fe) return 0;
    copy_spawn(fe, parent, d, spd, color);
    idx = foe_index_of(fe);
    runner_setup(idx);
    g_cmd_used[idx] = 0;              /* QSCR：不走 VM 路径 */
    foe_mark(fe, ACTIVE_BULLET);
    fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
    foe_sync_appearance(fe);
    if (fe->limiter) fe->limiter->cnt++;
    return fe;
}"""
assert a in s, 'active wrapper'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')

# ---------- 2) bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 2a) extern
a = "extern void qscr_runner_setup(int idx);   /* QSCR 弹的 runner vtable 安装 */"
b = """extern void qscr_runner_setup(int idx);   /* QSCR 弹的 runner vtable 安装 */
extern Foe* qscr_add_foe_active(Foe* fe, int dir_unit, int spd_int, uint32_t color);"""
assert a in s, 'extern active'
s = s.replace(a, b, 1)

# 2b) 编译器：Q_FIREV 加 has_action 标志
a = """        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIREV;
        {   uint16_t ee = (uint16_t)e;
            uint16_t fn = (uint16_t)node;
            memcpy(w, &fn, 2); w += 2;
            memcpy(w, &ee, 2); w += 2;
        }
        return w;"""
b = """        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIREV;
        {   uint16_t ee = (uint16_t)e;
            uint16_t fn = (uint16_t)node;
            uint8_t  ha = 0;
            memcpy(w, &fn, 2); w += 2;
            memcpy(w, &ee, 2); w += 2;
            /* has_action：bullet 定义有 action/actionRef 子节点 → active 路径
             * （无 morph、spc=ACTIVE_BULLET、设 shapeType），与 VM 一致。 */
            *w++ = ha;
        }
        return w;"""
assert a in s, 'firev emit'
s = s.replace(a, b, 1)

# 2c) 执行器：读标志并分流
a = """            uint16_t fn, entry;
            int64_t dir_v, spd_v;
            Foe* nfe;
            memcpy(&fn, g_qscr_pool + c->pc, 2); c->pc += 2;
            memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;"""
b = """            uint16_t fn, entry;
            uint8_t ha;
            int64_t dir_v, spd_v;
            Foe* nfe;
            memcpy(&fn, g_qscr_pool + c->pc, 2); c->pc += 2;
            memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
            ha = g_qscr_pool[c->pc++];"""
assert a in s, 'firev decode'
s = s.replace(a, b, 1)

a = """            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);
                if ((int)nfe->barrage != (int)c->prog) {"""
b = """            nfe = ha ? qscr_add_foe_active(fe, foe_deg_to_unit((fix_t)dir_v),
                                           foe_spd_to_int((fix_t)spd_v), fe->color + 1)
                     : qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);
                if ((int)nfe->barrage != (int)c->prog) {"""
assert a in s, 'firev dispatch'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE (has_action 编译期置位待补)')
