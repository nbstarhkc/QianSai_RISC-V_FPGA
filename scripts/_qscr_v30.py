#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""QSCR v3.0: wait 改 actTurn 累积语义（行为对齐②，QSCR 弹数 +30% 的根因）。

VM 语义（bml_run_wait + bml_is_turn_end）：
  wait: im->actTurn += frame;  im->act = BML_NULL;      // 只推进时间轴
  bml_run_sub 的 while 条件含 !bml_is_turn_end(im)：
      turn_end = impl_is_end || im->actTurn > im->endTurn(=当步 g_bml_turn)
  actTurn 只在 == -1 时初始化（g_bml_turn），**不随 action 重置** → 跨 action 累积。

QSCR 旧实现：c->wait = n; return;（相对挂起，每次重算）→ 节奏偏快 → 弹数 +30%。

新实现：
  ctx 加 int actTurn（init = -1）；
  Q_WAITF: c->actTurn += frame;  break;      // 不 return
  指令循环顶部: if (actTurn == -1) actTurn = g_bml_turn;
                if (actTurn > g_bml_turn) return;   // 模拟 bml_is_turn_end
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'

# ---------- 1) bml_qscr.h: ctx 加 actTurn ----------
p = ROOT + r'\bml_qscr.h'
s = io.open(p, encoding='utf-8').read()
a = """    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;"""
b = """    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;
    int      actTurn;     /* v3.0：VM 语义的逻辑时间轴（-1 = 未初始化） */"""
assert a in s, 'ctx actTurn'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_qscr.h ok')

# ---------- 2) bml_vm.c ----------
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

# 2a) ctx_init 初始化 actTurn
a = """    c->prog = (uint16_t)prog;
    c->loop_top = 0;"""
b = """    c->prog = (uint16_t)prog;
    c->loop_top = 0;
    c->actTurn = -1;                  /* VM 语义：首次执行时置为 g_bml_turn */"""
assert a in s, 'ctx_init actTurn'
s = s.replace(a, b, 1)

# 2b) Q_FIRE 挂 ctx 处也要清 actTurn（复用 qscr_ctx_init 已覆盖；弹定义段入口单独设）
a = """                    QscrCtx* nc = &g_qscr_ctx[ni].base;
                    qscr_ctx_init(ni, (uint32_t)c->prog);
                    nc->pc = entry;            /* 弹定义段入口（非程序主入口） */"""
b = """                    QscrCtx* nc = &g_qscr_ctx[ni].base;
                    qscr_ctx_init(ni, (uint32_t)c->prog);
                    nc->pc = entry;            /* 弹定义段入口（非程序主入口） */
                    nc->actTurn = -1;"""
assert a in s, 'fire attach actTurn'
s = s.replace(a, b, 1)

# 2c) Q_WAITF 改 actTurn（不挂起）
a = """        case Q_WAITF: {
            uint32_t tf;
            int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v < 0) v = 0;
            if (v > 65535) v = 65535;
            c->wait = (uint16_t)v;
            return;
        }"""
b = """        case Q_WAITF: {
            /* v3.0：与 bml_run_wait 同语义 —— 只推进逻辑时间轴，不挂起。
             * 循环顶部的 actTurn > g_bml_turn 检查负责"停本步"（等价
             * bml_is_turn_end），actTurn 跨 action 累积、不重置。 */
            uint32_t tf;
            int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v > 0) c->actTurn += (int)v;
            break;
        }"""
assert a in s, 'waitf actTurn'
s = s.replace(a, b, 1)

# 2d) 循环顶部加 actTurn 检查（替代旧 wait 挂起）
a = """    if (c->wait) { c->wait--; return; }
    for (;;) {
        uint8_t op;"""
b = """    for (;;) {
        uint8_t op;
        /* v3.0：模拟 bml_is_turn_end —— 逻辑时间轴未到则停本步（保留 pc） */
        if (c->actTurn == -1) c->actTurn = g_bml_turn;
        if (c->actTurn > g_bml_turn) return;"""
assert a in s, 'loop top actTurn'
s = s.replace(a, b, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('bml_vm.c ok')
print('ALL DONE')
