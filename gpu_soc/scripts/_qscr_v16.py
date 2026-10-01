#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v1.6: 修正 wait 的 term 读法（节点自身 formulaRoot，见 bml_run_wait）。"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

a = """    case BML_N_wait: {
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
b = """    case BML_N_wait: {
        /* term 的值是 **wait 节点自身**的 formulaRoot（见 bml_run_wait:
         * bml_f_to_int(bml_number(im, im->act))），不是子节点。 */
        uint32_t k2, tf = n->formulaRoot;
        if (w + 5 > end) return 0;
        if (tf == BML_NULL) { g_qscr_fr[5]++; return 0; }
        for (k2 = 0; k2 < n->childCount; k2++) {
            uint32_t c = p->children[n->firstChild + k2];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction || cn->name == BML_N_speed) { g_qscr_fr[4]++; return 0; }
        }
        *w++ = Q_WAITF;
        memcpy(w, &tf, 4); w += 4;
        return w;
    }"""
assert a in s, 'wait branch v1.6'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('wait fixed')
