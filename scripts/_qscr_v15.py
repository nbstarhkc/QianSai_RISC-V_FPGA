#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v1.5: 给 fire/wait 加公式参数支持（复用 fx_eval）。

问题（板上实测 fr 分布）：v1 只接受纯常量公式，而弹幕的 wait/repeat/fire
参数大量使用 rank/rand 公式 —— 覆盖率 0/68。

方案：新增 Q_WAITF / Q_FIREF，参数为 fpool 索引，执行器调 fx_eval。
常量情况 fx_eval 也很快（折叠后是 BML_F_const，一次 switch 返回）。
repeat 的公式循环 v1.5 暂不支持（需运行期循环状态，留 v2）。
"""
import io, sys

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) bml_qscr.h: 新指令 ----------
p = ROOT + r'\bml_qscr.h'
s = io.open(p, encoding='utf-8').read()
a = "#define Q_VANISH 0x83"
b = """#define Q_VANISH 0x83
/* v1.5：参数来自公式（fpool 索引，执行器调 fx_eval；0xFFFFFFFF = 无公式/0）。
 * wait 步数 = fx_eval(fidx)/FIX_ONE；fire 的 dir/spd 同理。 */
#define Q_WAITF  0x84   /* + u32 fidx */
#define Q_FIREF  0x85   /* + u16 entry + u32 dir_fidx + u32 spd_fidx */"""
assert a in s, 'Q_VANISH'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_qscr.h ok')

# ---------- 2) bml_vm.c: 编译器改公式参数 ----------
p = ROOM = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 2a) fire 分支：不再要求常量，改为记录 fidx
a = """    case BML_N_fire: {
        uint32_t bnode = BML_NULL, dir_f = BML_NULL, spd_f = BML_NULL;
        const BmlNode* bn;
        int64_t dir_v = 0, spd_v = 0;
        uint32_t e, k2;
        if (w + 24 > end) return 0;"""
b = """    case BML_N_fire: {
        uint32_t bnode = BML_NULL, dir_f = BML_NULL, spd_f = BML_NULL;
        const BmlNode* bn;
        uint32_t e, k2;
        if (w + 12 > end) return 0;"""
assert a in s, 'fire head'
s = s.replace(a, b, 1)

# 2b) fire：删掉常量检查
a = """        if (bnode == BML_NULL) { g_qscr_fr[2]++; return 0; }
        if (dir_f != BML_NULL && !qscr_eval_const(p->fpool, dir_f, &dir_v)) { g_qscr_fr[1]++; return 0; }
        if (spd_f != BML_NULL && !qscr_eval_const(p->fpool, spd_f, &spd_v)) { g_qscr_fr[1]++; return 0; }"""
b = """        if (bnode == BML_NULL) { g_qscr_fr[2]++; return 0; }"""
assert a in s, 'fire const check'
s = s.replace(a, b, 1)

# 2c) fire：发射指令改 Q_FIREF + 两个 fidx
a = """        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIRE;
        {   uint16_t ee = (uint16_t)e;
            memcpy(w, &ee, 2); w += 2;
            memcpy(w, &dir_v, 8); w += 8;
            memcpy(w, &spd_v, 8); w += 8;
        }
        return w;"""
b = """        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIREF;
        {   uint16_t ee = (uint16_t)e;
            uint32_t df = (dir_f == BML_NULL) ? 0xFFFFFFFFu : dir_f;
            uint32_t sf = (spd_f == BML_NULL) ? 0xFFFFFFFFu : spd_f;
            memcpy(w, &ee, 2); w += 2;
            memcpy(w, &df, 4); w += 4;
            memcpy(w, &sf, 4); w += 4;
        }
        return w;"""
assert a in s, 'fire emit'
s = s.replace(a, b, 1)

# 2d) wait 分支：改为 Q_WAITF + fidx（不再要求常量）
a = """    case BML_N_wait: {
        int64_t v = 0;
        uint32_t k2, have_term = 0;
        if (w + 4 > end) return 0;
        for (k2 = 0; k2 < n->childCount; k2++) {
            uint32_t c = p->children[n->firstChild + k2];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction || cn->name == BML_N_speed) { g_qscr_fr[4]++; return 0; }
            if (cn->name == BML_N_term) {
                if (cn->formulaRoot == BML_NULL) { g_qscr_fr[5]++; return 0; }
                if (!qscr_eval_const(p->fpool, cn->formulaRoot, &v)) { g_qscr_fr[5]++; return 0; }
                have_term = 1;
            }
        }
        if (!have_term) { g_qscr_fr[5]++; return 0; }
        v /= FIX_ONE;
        if (v < 0) v = 0;
        if (v > 65535) v = 65535;
        *w++ = Q_WAIT16;
        {   uint16_t nn = (uint16_t)v;
            memcpy(w, &nn, 2); w += 2;
        }
        return w;
    }"""
b = """    case BML_N_wait: {
        uint32_t k2, have_term = 0, tf = 0xFFFFFFFFu;
        if (w + 5 > end) return 0;
        for (k2 = 0; k2 < n->childCount; k2++) {
            uint32_t c = p->children[n->firstChild + k2];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction || cn->name == BML_N_speed) { g_qscr_fr[4]++; return 0; }
            if (cn->name == BML_N_term) {
                if (cn->formulaRoot == BML_NULL) { g_qscr_fr[5]++; return 0; }
                tf = cn->formulaRoot;      /* v1.5：公式在运行期求值 */
                have_term = 1;
            }
        }
        if (!have_term) { g_qscr_fr[5]++; return 0; }
        *w++ = Q_WAITF;
        memcpy(w, &tf, 4); w += 4;
        return w;
    }"""
assert a in s, 'wait branch'
s = s.replace(a, b, 1)

# 2e) 执行器：处理 Q_WAITF / Q_FIREF（构造假 BmlImpl 调 fx_eval）
a = """        case Q_FIRE: {
            uint16_t entry;
            int64_t dir_v, spd_v;
            Foe* nfe;
            memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
            memcpy(&dir_v, g_qscr_pool + c->pc, 8); c->pc += 8;
            memcpy(&spd_v, g_qscr_pool + c->pc, 8); c->pc += 8;
            nfe = foe_get_next();
            if (!nfe) return;
            qscr_add_foe_normal(nfe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);"""
b = """        case Q_WAITF: {
            uint32_t tf;
            int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v < 0) v = 0;
            if (v > 65535) v = 65535;
            c->wait = (uint16_t)v;
            return;
        }
        case Q_FIRE:
        case Q_FIREF: {
            uint16_t entry;
            int64_t dir_v = 0, spd_v = 0;
            Foe* nfe;
            if (op == Q_FIRE) {
                memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
                memcpy(&dir_v, g_qscr_pool + c->pc, 8); c->pc += 8;
                memcpy(&spd_v, g_qscr_pool + c->pc, 8); c->pc += 8;
            } else {
                uint32_t df, sf;
                memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
                memcpy(&df, g_qscr_pool + c->pc, 4); c->pc += 4;
                memcpy(&sf, g_qscr_pool + c->pc, 4); c->pc += 4;
                dir_v = qscr_eval(p, r, df);
                spd_v = qscr_eval(p, r, sf);
            }
            nfe = foe_get_next();
            if (!nfe) return;
            qscr_add_foe_normal(nfe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);"""
assert a in s, 'exec fire'
s = s.replace(a, b, 1)

# 2f) qscr_step 签名加 runner + 求值辅助
a = """void qscr_step(uint32_t foe_idx, Foe* fe, const BmlParser* p, uint32_t prog,
               int is_battery)
{
    (void)p; (void)prog;   /* 上下文自带 pc/prog；parser 参数留作 v2 */
    QscrCtx* c;"""
b = """/* v1.5：公式求值（复用解释器的 fx_eval）。QSCR 弹没有 VM 实例，构造一个
 * 栈上假 BmlImpl：只需 parser（fpool）+ runner（rand/rank）+ 空冷区
 * （nparams=0 → param 走 default FIX_ONE，与 top action 语义一致）。 */
static fix_t qscr_eval(const BmlParser* p, BmlRunner* r, uint32_t fidx)
{
    BmlImpl fake;
    BmlCold cold;
    if (fidx == 0xFFFFFFFFu) return 0;
    memset(&fake, 0, sizeof(fake));
    memset(&cold, 0, sizeof(cold));
    fake.parser = p;
    fake.runner = r;
    fake.cold = &cold;
    return fx_eval(&fake, fidx);
}

void qscr_step(uint32_t foe_idx, Foe* fe, const BmlParser* p, BmlRunner* r,
               uint32_t prog, int is_battery)
{
    (void)prog;   /* 上下文自带 pc/prog */
    QscrCtx* c;"""
assert a in s, 'qscr_step sig'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')

# ---------- 3) foe_sim.c: 传 runner ----------
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()
a = """            extern void qscr_step(uint32_t, Foe*, const BmlParser*, uint32_t, int);
            if (g_use_qscr && qscr_ctx_used((uint32_t)i)) {
                const BmlParser* qp = foe_barrage(fe->barrage);
                uint32_t t_b0 = FOE_PROF_TICK();
                if (qp) qscr_step((uint32_t)i, fe, qp, fe->barrage, fe->spc == BATTERY);
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
            }"""
b = """            extern void qscr_step(uint32_t, Foe*, const BmlParser*, BmlRunner*, uint32_t, int);
            if (g_use_qscr && qscr_ctx_used((uint32_t)i)) {
                const BmlParser* qp = foe_barrage(fe->barrage);
                uint32_t t_b0 = FOE_PROF_TICK();
                if (qp) qscr_step((uint32_t)i, fe, qp, &g_runner[i], fe->barrage,
                                  fe->spc == BATTERY);
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
            }"""
assert a in s, 'foe_sim call'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')
print('ALL DONE')
