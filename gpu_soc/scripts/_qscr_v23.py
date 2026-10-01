#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.3: fire 全型支持（aim/relative/sequence）—— 复用 bml_run_fire 求值。

问题：编译器只接受 direction/speed 为 none/absolute 型，其余直接失败（且不
计数）—— aim/relative/sequence 在弹幕里很常见，这是 fail=53 里未归类的部分。

方案：新指令 Q_FIREV u16 fire_node u16 entry
  执行时：vm->act = fire_node; bml_run_fire(vm) → cold->dir/spd 正确求值
         （bml_set_direction/speed 处理全部型）→ 用它建弹。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) bml_qscr.h ----------
p = ROOT + r'\bml_qscr.h'
s = io.open(p, encoding='utf-8').read()
a = "#define Q_ACCEL     0x8A   /* + u16 node */"
b = """#define Q_ACCEL     0x8A   /* + u16 node */
/* v2.3：fire 全型（aim/relative/sequence）—— 携带 fire 节点索引，执行时
 * 复用 bml_run_fire 求值 dir/spd 到 cold，再建弹。 */
#define Q_FIREV     0x8B   /* + u16 fire_node + u16 entry */"""
assert a in s, 'ops'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_qscr.h ok')

# ---------- 2) bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 2a) 编译器 fire 分支：去掉型检查，编译成 Q_FIREV
a = """        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction) {
                if (cn->type != BML_T_none && cn->type != BML_T_absolute) return 0;
                dir_f = cn->formulaRoot;
            } else if (cn->name == BML_N_speed) {
                if (cn->type != BML_T_none && cn->type != BML_T_absolute) return 0;
                spd_f = cn->formulaRoot;
            } else if (cn->name == BML_N_bullet || cn->name == BML_N_bulletRef) {
                bnode = c;
            }
        }
        if (bnode == BML_NULL) { g_qscr_fr[2]++; return 0; }"""
b = """        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction) dir_f = cn->formulaRoot;
            else if (cn->name == BML_N_speed) spd_f = cn->formulaRoot;
            else if (cn->name == BML_N_bullet || cn->name == BML_N_bulletRef)
                bnode = c;
        }
        (void)dir_f; (void)spd_f;   /* v2.3：改由 bml_run_fire 运行期求值 */
        if (bnode == BML_NULL) { g_qscr_fr[2]++; return 0; }"""
assert a in s, 'fire compile head'
s = s.replace(a, b, 1)

# 2b) 发射指令改 Q_FIREV（fire_node + entry）
a = """        *w++ = Q_END;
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
b = """        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIREV;
        {   uint16_t ee = (uint16_t)e;
            uint16_t fn = (uint16_t)node;
            memcpy(w, &fn, 2); w += 2;
            memcpy(w, &ee, 2); w += 2;
        }
        return w;"""
assert a in s, 'fire emit'
s = s.replace(a, b, 1)

# 2c) 执行器：Q_FIREV（复用 bml_run_fire 求值）
a = """        case Q_FIRE:
        case Q_FIREF: {
            uint16_t entry;
            int64_t dir_v = 0, spd_v = 0;
            Foe* nfe;
            if (op == Q_FIRE) {"""
b = """        case Q_FIREV: {
            /* v2.3：vm->act = fire 节点 → bml_run_fire 求值（全部型：
             * aim/relative/sequence 都由 bml_set_direction/speed 处理）
             * → 用 cold->dir/spd 建弹。 */
            uint16_t fn, entry;
            int64_t dir_v, spd_v;
            Foe* nfe;
            memcpy(&fn, g_qscr_pool + c->pc, 2); c->pc += 2;
            memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
            if (!c->vm || fn >= p->hdr->nodeCount) break;
            c->vm->parser = p;
            c->vm->runner = r;
            c->vm->act = fn;
            if (c->vm->actTurn == -1) c->vm->actTurn = g_bml_turn;
            bml_run_fire(c->vm);
            dir_v = c->vm->cold->dir;
            spd_v = c->vm->cold->spd;
            c->vm->act = BML_NULL;
            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);
                if ((int)nfe->barrage != (int)c->prog) {
                    if (nfe->barrage < QSCR_MAX_PROGRAMS && g_qscr_ok[nfe->barrage]) {
                        qscr_ctx_init(ni, nfe->barrage);
                    } else {
                        g_qscr_ctx_used[ni] = 0;
                        g_qscr_fr[12]++;
                    }
                } else if (entry != 0xFFFFu && entry < g_qscr_used) {
                    QscrCtx* nc = &g_qscr_ctx[ni].base;
                    qscr_ctx_init(ni, (uint32_t)c->prog);
                    nc->pc = entry;
                } else {
                    g_qscr_ctx_used[ni] = 0;
                }
            }
            break;
        }
        case Q_FIRE:
        case Q_FIREF: {
            uint16_t entry;
            int64_t dir_v = 0, spd_v = 0;
            Foe* nfe;
            if (op == Q_FIRE) {"""
assert a in s, 'exec firev'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE')
