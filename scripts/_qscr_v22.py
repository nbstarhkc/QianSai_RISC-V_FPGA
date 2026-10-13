#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v2.2: changeDir/changeSpeed/accel 支持（+15 程序），复用现成 ramp 逻辑。

思路：QSCR 弹配一套真 VM 状态（BmlImpl + BmlCold），
- 每步 qscr_step 开头调 bml_changes(&vm) —— 应用 ramp（与 VM 语义 100% 一致）；
- 新指令 Q_CHANGEDIR/Q_CHANGESPD/Q_ACCEL 携带 **node_idx**，执行时设 vm.act
  并调现成的 bml_run_change_direction/change_speed/accel。

内存：QscrCtxExt = BmlImpl(72) + BmlCold(456) + QscrCtx(20) ≈ 552 B
      × 1024 = 565 KB —— **OCR bss 只有 12 KB，必须 DDR 分配**（rr_arena_alloc）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) bml_qscr.h ----------
p = ROOT + r'\bml_qscr.h'
s = io.open(p, encoding='utf-8').read()
a = "#define Q_LOOPEND 0x87"
b = """#define Q_LOOPEND 0x87
/* v2.2：changeDir/changeSpeed/accel —— 携带 node 索引，执行时复用 VM 的
 * bml_run_change_* + 每步 bml_changes（ramp 语义 100% 一致）。 */
#define Q_CHANGEDIR 0x88   /* + u16 node */
#define Q_CHANGESPD 0x89   /* + u16 node */
#define Q_ACCEL     0x8A   /* + u16 node */"""
assert a in s, 'ops'
s = s.replace(a, b, 1)

a = """typedef struct {
    uint16_t pc;          /* 流内偏移 */
    uint16_t wait;        /* 剩余等待步数 */
    uint16_t prog;        /* 所属程序（BATTERY Q_END 重启用） */
    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;
    struct { uint16_t cnt; uint16_t pc; uint16_t end; } loop[QSCR_LOOP_MAX];
} QscrCtx;"""
b = """struct BmlImpl;   /* 前向声明（真 VM 状态由执行器侧分配，见 QscrCtxExt） */
struct BmlCold;

typedef struct {
    uint16_t pc;          /* 流内偏移 */
    uint16_t wait;        /* 剩余等待步数 */
    uint16_t prog;        /* 所属程序（BATTERY Q_END 重启用） */
    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;
    struct { uint16_t cnt; uint16_t pc; uint16_t end; } loop[QSCR_LOOP_MAX];
    /* v2.2：changeDir/changeSpeed/accel 的 ramp 状态与每步应用。
     * 由 bml_vm.c 的 QscrCtxExt 指向真 BmlImpl/BmlCold（DDR 分配）。 */
    struct BmlImpl* vm;
    struct BmlCold* cold;
} QscrCtx;"""
assert a in s, 'ctx'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_qscr.h ok')

# ---------- 2) bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 2a) ctx 数组改指针 + Ext 结构 + 分配入口
a = "static QscrCtx  g_qscr_ctx[QSCR_MAX_CONTEXTS];"
b = """/* QscrCtxExt：每弹的 QSCR 上下文 + 真 VM 状态（ramp 用）。552 B × 1024 =
 * 565 KB —— OCR bss 仅 12 KB，必须 DDR 分配（foe_pools_init 调 qscr_ctx_alloc）。 */
typedef struct {
    BmlImpl vm;
    BmlCold cold;
    QscrCtx base;
} QscrCtxExt;
static QscrCtxExt* g_qscr_ctx;

void qscr_ctx_alloc(void* mem)
{
    g_qscr_ctx = (QscrCtxExt*)mem;
}"""
assert a in s, 'ctx array'
s = s.replace(a, b, 1)

# 2b) ctx_used / ctx_init / clear 改用 base 与空指针防御
a = """int qscr_ctx_used(uint32_t foe_idx)
{
    return (foe_idx < QSCR_MAX_CONTEXTS) ? g_qscr_ctx_used[foe_idx] : 0;
}"""
b = """int qscr_ctx_used(uint32_t foe_idx)
{
    return (g_qscr_ctx && foe_idx < QSCR_MAX_CONTEXTS) ? g_qscr_ctx_used[foe_idx] : 0;
}"""
assert a in s, 'ctx_used'
s = s.replace(a, b, 1)

a = """int qscr_ctx_init(uint32_t foe_idx, uint32_t prog)
{
    if (foe_idx >= QSCR_MAX_CONTEXTS || prog >= QSCR_MAX_PROGRAMS) return 0;
    if (!g_qscr_ok[prog]) return 0;
    g_qscr_ctx[foe_idx].pc = g_qscr_entry[prog];
    g_qscr_ctx[foe_idx].wait = 0;
    g_qscr_ctx[foe_idx].prog = (uint16_t)prog;
    g_qscr_ctx_used[foe_idx] = 1;
    return 1;
}"""
b = """int qscr_ctx_init(uint32_t foe_idx, uint32_t prog)
{
    QscrCtx* c;
    if (!g_qscr_ctx || foe_idx >= QSCR_MAX_CONTEXTS || prog >= QSCR_MAX_PROGRAMS) return 0;
    if (!g_qscr_ok[prog]) return 0;
    c = &g_qscr_ctx[foe_idx].base;
    c->pc = g_qscr_entry[prog];
    c->wait = 0;
    c->prog = (uint16_t)prog;
    c->loop_top = 0;
    c->vm = &g_qscr_ctx[foe_idx].vm;
    c->cold = &g_qscr_ctx[foe_idx].cold;
    /* 真 VM 状态初始化：ramp 标志清零、actTurn=-1（bml_changes 用 turn） */
    memset(c->vm, 0, sizeof(BmlImpl));
    memset(c->cold, 0, sizeof(BmlCold));
    c->vm->cold = c->cold;
    c->vm->actTurn = -1;
    g_qscr_ctx_used[foe_idx] = 1;
    return 1;
}"""
assert a in s, 'ctx_init'
s = s.replace(a, b, 1)

# 2c) qscr_step：c 改指 base，开头应用 ramp
a = """    (void)prog;   /* 上下文自带 pc/prog */
#ifdef RR_QSCR_NOEXEC
    (void)is_battery; return;   /* 二分定位：只分配 ctx、不执行指令 */
#endif
    QscrCtx* c;
    if (foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx_used[foe_idx]) return;
    c = &g_qscr_ctx[foe_idx];
    if (c->wait) { c->wait--; return; }"""
b = """    (void)prog;   /* 上下文自带 pc/prog */
#ifdef RR_QSCR_NOEXEC
    (void)is_battery; return;   /* 二分定位：只分配 ctx、不执行指令 */
#endif
    QscrCtx* c;
    if (!g_qscr_ctx || foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx_used[foe_idx]) return;
    c = &g_qscr_ctx[foe_idx].base;
    /* v2.2：每步先应用 changeDir/changeSpeed/accel 的 ramp（与 VM 同源函数） */
    if (c->vm) {
        c->vm->parser = p;
        c->vm->runner = r;
        c->vm->end = 0;
        bml_changes(c->vm);
    }
    if (c->wait) { c->wait--; return; }"""
assert a in s, 'step head'
s = s.replace(a, b, 1)

# 2d) 执行器：新指令
a = """        case Q_VANISH:
            foe_remove_forced(fe);
            g_qscr_ctx_used[foe_idx] = 0;
            return;"""
b = """        case Q_CHANGEDIR:
        case Q_CHANGESPD:
        case Q_ACCEL: {
            /* 复用 VM 的 change 实现（ramp 状态存在 ctx 的 cold 里，
             * 每步由 bml_changes 应用）—— 语义与解释器 100% 一致。 */
            uint16_t nd;
            memcpy(&nd, g_qscr_pool + c->pc, 2); c->pc += 2;
            if (c->vm && nd < p->hdr->nodeCount) {
                c->vm->act = nd;
                if (c->vm->actTurn == -1) c->vm->actTurn = g_bml_turn;
                if (op == Q_CHANGEDIR)      bml_run_change_direction(c->vm);
                else if (op == Q_CHANGESPD) bml_run_change_speed(c->vm);
                else                        bml_run_accel(c->vm);
                c->vm->act = BML_NULL;      /* 清 act：下步走 ramp 应用路径 */
            }
            break;
        }
        case Q_VANISH:
            foe_remove_forced(fe);
            g_qscr_ctx_used[foe_idx] = 0;
            return;"""
assert a in s, 'exec change ops'
s = s.replace(a, b, 1)

# 2e) 编译器：三类节点编译成带 node 索引的指令
a = """    default:
        g_qscr_fr[0]++;
        return 0;
    }
}"""
b = """    case BML_N_changeDirection:
        if (w + 3 > end) return 0;
        *w++ = Q_CHANGEDIR;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    case BML_N_changeSpeed:
        if (w + 3 > end) return 0;
        *w++ = Q_CHANGESPD;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    case BML_N_accel:
        if (w + 3 > end) return 0;
        *w++ = Q_ACCEL;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    default:
        g_qscr_fr[0]++;
        return 0;
    }
}"""
assert a in s, 'compile change ops'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')

# ---------- 3) foe_sim.c: DDR 分配 ctx ----------
p = ROOT + r'\foe_sim.c'
s = io.open(p, encoding='utf-8').read()
a = """    g_cmd_used_p= (uint8_t*)rr_arena_alloc((uint32_t)FOE_MAX, 8);"""
b = """    g_cmd_used_p= (uint8_t*)rr_arena_alloc((uint32_t)FOE_MAX, 8);
    {   /* QSCR 上下文（含每弹真 VM 状态 ~552 B）→ DDR（OCR bss 仅 12 KB） */
        extern void qscr_ctx_alloc(void*);
        void* qmem = rr_arena_alloc(560u * 1024u, 8);
        if (qmem) { memset(qmem, 0, 560u * 1024u); qscr_ctx_alloc(qmem); }
    }"""
assert a in s, 'arena alloc'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('foe_sim.c ok')
print('ALL DONE')
