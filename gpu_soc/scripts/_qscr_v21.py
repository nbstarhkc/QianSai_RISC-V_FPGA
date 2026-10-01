#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.1: repeat 公式循环（+23 程序）。

新增指令：
  Q_REPEATF  u32 times_fidx, u16 body_len   —— 循环体紧跟在后面
  Q_LOOPEND                                  —— 体尾：计数减 1，未到 0 回跳

QscrCtx 加循环栈（2 层，静态分析最大嵌套 2）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) bml_qscr.h ----------
p = ROOT + r'\bml_qscr.h'
s = io.open(p, encoding='utf-8').read()
a = "#define Q_FIREF  0x85   /* + u16 entry + u32 dir_fidx + u32 spd_fidx */"
b = """#define Q_FIREF  0x85   /* + u16 entry + u32 dir_fidx + u32 spd_fidx */
/* v2.1：repeat 公式循环。Q_REPEATF 后紧跟循环体，体尾是 Q_LOOPEND。 */
#define Q_REPEATF 0x86  /* + u32 times_fidx + u16 body_len */
#define Q_LOOPEND 0x87"""
assert a in s, 'qscr ops'
s = s.replace(a, b, 1)
a = """typedef struct {
    uint16_t pc;          /* 流内偏移 */
    uint16_t wait;        /* 剩余等待步数 */
    uint16_t prog;        /* 所属程序（BATTERY Q_END 重启用） */
} QscrCtx;"""
b = """#define QSCR_LOOP_MAX 2   /* 静态分析：repeat 嵌套最大 2 层 */

typedef struct {
    uint16_t pc;          /* 流内偏移 */
    uint16_t wait;        /* 剩余等待步数 */
    uint16_t prog;        /* 所属程序（BATTERY Q_END 重启用） */
    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;
    struct { uint16_t cnt; uint16_t pc; uint16_t end; } loop[QSCR_LOOP_MAX];
} QscrCtx;"""
assert a in s, 'ctx'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_qscr.h ok')

# ---------- 2) bml_vm.c 编译器：repeat 改公式循环 ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

a = """    case BML_N_repeat: {
        uint32_t times_node = BML_NULL, act_node = BML_NULL, t;
        int64_t times_v = 0;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_times) times_node = c;
            else if (cn->name == BML_N_action || cn->name == BML_N_actionRef)
                act_node = c;
        }
        if (act_node == BML_NULL || times_node == BML_NULL) { g_qscr_fr[7]++; return 0; }
        {   const BmlNode* tn = &p->nodes[times_node];
            if (tn->formulaRoot == BML_NULL) { g_qscr_fr[6]++; return 0; }
            if (!qscr_eval_const(p->fpool, tn->formulaRoot, &times_v)) { g_qscr_fr[6]++; return 0; }
        }
        times_v /= FIX_ONE;
        if (times_v < 0 || times_v > 4096) return 0;
        if (p->nodes[act_node].name == BML_N_actionRef) {
            act_node = p->actionRef[p->nodes[act_node].refID];
            if (act_node == BML_NULL || act_node >= p->hdr->nodeCount) return 0;
        }
        for (t = 0; t < (uint32_t)times_v; t++) {
            uint8_t* w2 = qscr_compile_node(p, act_node, w, end, entry_out);
            if (!w2) return 0;
            w = w2;
        }
        return w;
    }"""
b = """    case BML_N_repeat: {
        /* v2.1：times 支持任意公式 —— 编译成运行期循环
         *   Q_REPEATF times_fidx body_len ; <body> ; Q_LOOPEND */
        uint32_t times_node = BML_NULL, act_node = BML_NULL, tf;
        uint8_t* len_slot;
        uint8_t* body_start;
        uint16_t bl;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_times) times_node = c;
            else if (cn->name == BML_N_action || cn->name == BML_N_actionRef)
                act_node = c;
        }
        if (act_node == BML_NULL || times_node == BML_NULL) { g_qscr_fr[7]++; return 0; }
        tf = p->nodes[times_node].formulaRoot;
        if (tf == BML_NULL) { g_qscr_fr[6]++; return 0; }
        if (p->nodes[act_node].name == BML_N_actionRef) {
            act_node = p->actionRef[p->nodes[act_node].refID];
            if (act_node == BML_NULL || act_node >= p->hdr->nodeCount) return 0;
        }
        if (w + 7 > end) return 0;
        *w++ = Q_REPEATF;
        memcpy(w, &tf, 4); w += 4;
        len_slot = w; w += 2;                 /* body_len 回填 */
        body_start = w;
        w = qscr_compile_node(p, act_node, w, end, entry_out);
        if (!w) return 0;
        if (w + 1 > end) return 0;
        *w++ = Q_LOOPEND;
        bl = (uint16_t)(w - body_start);
        memcpy(len_slot, &bl, 2);
        return w;
    }"""
assert a in s, 'repeat compile'
s = s.replace(a, b, 1)

# 3) 执行器：Q_REPEATF / Q_LOOPEND
a = """        case Q_VANISH:
            foe_remove_forced(fe);
            g_qscr_ctx_used[foe_idx] = 0;
            return;"""
b = """        case Q_REPEATF: {
            uint32_t tf; uint16_t bl; int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            memcpy(&bl, g_qscr_pool + c->pc, 2); c->pc += 2;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v <= 0) { c->pc += bl; break; }        /* 0 次：跳过体 */
            if (v > 255) v = 255;                       /* 上限防爆 */
            if (c->loop_top >= QSCR_LOOP_MAX) { c->pc += bl; break; }
            c->loop[c->loop_top].cnt = (uint16_t)v;
            c->loop[c->loop_top].pc = c->pc;
            c->loop[c->loop_top].end = (uint16_t)(c->pc + bl);
            c->loop_top++;
            break;                                      /* 进入体 */
        }
        case Q_LOOPEND: {
            if (c->loop_top == 0) break;
            if (c->loop[c->loop_top - 1].cnt > 1) {
                c->loop[c->loop_top - 1].cnt--;
                c->pc = c->loop[c->loop_top - 1].pc;    /* 回跳 */
            } else {
                c->loop_top--;
            }
            break;
        }
        case Q_VANISH:
            foe_remove_forced(fe);
            g_qscr_ctx_used[foe_idx] = 0;
            return;"""
assert a in s, 'exec repeat'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE')
