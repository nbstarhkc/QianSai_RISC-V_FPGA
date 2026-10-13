#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""第二期：QSCR→QSC1 转换器 + 覆盖率统计。

转换规则（硬件只做"顺序执行 + 计时"，求值与建弹留给 CPU）：
  Q_END            → W_END
  Q_WAITF tf       → W_WAIT n     （tf 必须**纯常量**公式，静态求值）
  Q_FIREV fn,e,ha  → W_FIRE fn    （fire 节点索引；CPU 收到后调 bml_run_fire 求值+建弹）
  其他（repeat/changedir/...）→ 整个程序不可转（回退 CPU 版 QSCR）

统计：加载时打印可转程序数（g_qsc1_n_ok/fail），决定硬件路径的覆盖面。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

CODE = r'''

/* ================================================================
 * QSCR → QSC1 转换器（第二期）：把 CPU 的变长字节流转成 FPGA 的 32-bit
 * 定长指令字。硬件只做"顺序执行 + WAIT 计时"，FIRE 输出节点索引由 CPU
 * 求值建弹（瞄准/相对/序列型需要运行期状态，硬件做不了）。
 * 不可转（含 repeat/changeDir/changeSpeed/accel、或非常量 wait）→ 回退 CPU。
 * ================================================================ */
uint32_t g_qsc1_n_ok, g_qsc1_n_fail;

/* 公式树是否**纯常量**（折叠后常量子树已是 BML_F_const）。 */
static int fx_is_const(const BmlFNode* fp, uint32_t idx)
{
    const BmlFNode* n;
    if (idx == BML_NULL || idx >= 4096u) return 0;
    n = &fp[idx];
    if (n->op == BML_F_const) return 1;
    if (n->op == BML_F_neg) return fx_is_const(fp, n->lhs);
    if (n->op >= BML_F_add && n->op <= BML_F_div)
        return fx_is_const(fp, n->lhs) && fx_is_const(fp, n->rhs);
    return 0;                       /* rand / rank / param：非常量 */
}

/* 静态求值纯常量公式（用 fx_eval + 假上下文，无需 runner）。 */
static int fx_const_value(const BmlFNode* fp, uint32_t idx, int64_t* out)
{
    if (!fx_is_const(fp, idx)) return 0;
    /* 纯常量树不含 rand/rank/param → fx_eval 不会碰 runner/cold */
    *out = fx_eval(0, 0);           /* 占位，下面直接算 */
    return 0;
}

/* 真正实现：递归求值（纯常量，不碰 runner/cold）。 */
static int fx_const_eval(const BmlFNode* fp, uint32_t idx, int64_t* out)
{
    const BmlFNode* n;
    if (idx == BML_NULL || idx >= 4096u) return 0;
    n = &fp[idx];
    switch (n->op) {
    case BML_F_const: *out = n->constVal; return 1;
    case BML_F_neg: {
        int64_t v;
        if (!fx_const_eval(fp, n->lhs, &v)) return 0;
        *out = -v; return 1;
    }
    case BML_F_add: case BML_F_sub: case BML_F_mul: case BML_F_div: {
        int64_t a, b;
        if (!fx_const_eval(fp, n->lhs, &a)) return 0;
        if (!fx_const_eval(fp, n->rhs, &b)) return 0;
        if (n->op == BML_F_add) *out = a + b;
        else if (n->op == BML_F_sub) *out = a - b;
        else if (n->op == BML_F_mul) *out = bml_sw_mul(a, b);
        else *out = bml_sw_div(a, b);
        return 1;
    }
    default: return 0;
    }
}

/* 转换一个程序的 QSCR 流。返回 word 数；0 = 不可转。 */
static uint32_t qscr_to_qsc1(const BmlParser* p, uint32_t prog,
                             uint32_t* out, uint32_t max_out)
{
    const uint8_t* s = g_qscr_stream(prog);
    uint32_t len = g_qscr_stream_len(prog);
    uint32_t pc = 0, n = 0;
    if (!s || !len) return 0;
    while (pc < len) {
        uint8_t op = s[pc++];
        if (n >= max_out) return 0;
        if (op == FX_END) { out[n++] = 0x00u; return n; }
        if (op == Q_WAITF) {
            uint32_t tf; int64_t v;
            if (pc + 4u > len) return 0;
            memcpy(&tf, s + pc, 4); pc += 4;
            if (!fx_const_eval(p->fpool, tf, &v)) return 0;   /* 非常量 wait：不可转 */
            v /= FIX_ONE;
            if (v < 0 || v > 255) return 0;
            out[n++] = 0x01u | ((uint32_t)v << 8);
            continue;
        }
        if (op == Q_FIREV) {
            uint16_t fn;
            if (pc + 5u > len) return 0;
            memcpy(&fn, s + pc, 2); pc += 2;   /* fire_node */
            pc += 2;                            /* entry（CPU 侧用） */
            pc += 1;                            /* has_action */
            out[n++] = 0x02u | ((uint32_t)fn << 8);
            continue;
        }
        return 0;   /* repeat / changedir / changespd / accel：不可转 */
    }
    return 0;
}

/* 加载期统计：有多少程序可转（决定硬件路径覆盖面）。 */
void qsc1_convert_all(const BmlParser** parsers, uint32_t count)
{
    static uint32_t outbuf[64];
    uint32_t i;
    g_qsc1_n_ok = g_qsc1_n_fail = 0;
    for (i = 0; i < count; i++) {
        if (!g_qscr_prog_ok(i)) { g_qsc1_n_fail++; continue; }
        if (qscr_to_qsc1(parsers[i], i, outbuf, 64u) > 0u) g_qsc1_n_ok++;
        else g_qsc1_n_fail++;
    }
    rr_printf("[rr] qsc1 convert ok=%u fail=%u\n", g_qsc1_n_ok, g_qsc1_n_fail);
}
'''

# 需要的访问器：g_qscr_stream / len / prog_ok（QSCR 流是按程序存的）
ACCESSORS = r'''

/* ---- QSCR 流的按程序访问器（转换器用；流池按程序顺序存放） ---- */
static const uint8_t* g_qscr_stream_tab[QSCR_MAX_PROGRAMS];
static uint32_t       g_qscr_stream_len_tab[QSCR_MAX_PROGRAMS];
static const uint8_t* g_qscr_stream(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? g_qscr_stream_tab[prog] : 0;
}
static uint32_t g_qscr_stream_len(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? g_qscr_stream_len_tab[prog] : 0u;
}
static int g_qscr_prog_ok(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? (int)g_qscr_ok[prog] : 0;
}
'''

s += ACCESSORS + CODE
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('converter appended')
