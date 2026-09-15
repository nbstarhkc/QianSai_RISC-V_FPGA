# -*- coding: utf-8 -*-
"""爆炸路径归因（第二版：用行列表，避免三引号里出现 */ 带来的解析问题）。
- 板端 UART 'k' 立刻打爆 boss（复现爆炸卡顿）
- 统计：fragdraw（d2_frag 次数）、seg（实际建命令的段数）、t_line（emit_line_c）、t_ec（emit_cell）
"""
import io

CRL = chr(13) + chr(10)
NL = chr(10)


def lines(*xs):
    return NL.join(xs)


# ---------------- draw2_sim.c ----------------
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else NL


def rep(old, new, label):
    global s
    o, n = old.replace(NL, CR), new.replace(NL, CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep(lines(
    '#ifdef RR_BULLET_PROF',
    '/* 子弹绘制归因（CLINT tick = 10ns；每帧清一次） */',
    'uint32_t g_t_shape, g_t_angmath, g_t_push;',
    'static inline uint32_t d2_tick(void) { return blit2_hal_tick(); }',
    '#else',
    'static inline uint32_t d2_tick(void) { return 0u; }',
    '#endif'),
    lines(
        '#ifdef RR_BULLET_PROF',
        '/* 子弹绘制归因（CLINT tick = 10ns；每帧清一次） */',
        'uint32_t g_t_shape, g_t_angmath, g_t_push;',
        'static inline uint32_t d2_tick(void) { return blit2_hal_tick(); }',
        '#else',
        'static inline uint32_t d2_tick(void) { return 0u; }',
        '#endif',
        '#ifdef RR_FRAG_PROF',
        'extern uint32_t g_n_fragdraw, g_n_seg, g_t_line, g_t_ec;',
        '#endif'),
    '计数器声明')

rep(lines(
    'uint32_t g_n_fragcall;',
    'void d2_frag(float x, float y, float z, float width, int r, int g, int b, int a,',
    '             int d1, int d2, int cp, int cidx)',
    '{',
    '    g_n_fragcall++;'),
    lines(
        'uint32_t g_n_fragcall;',
        '#ifdef RR_FRAG_PROF',
        'uint32_t g_n_fragdraw;',
        '#endif',
        'void d2_frag(float x, float y, float z, float width, int r, int g, int b, int a,',
        '             int d1, int d2, int cp, int cidx)',
        '{',
        '    g_n_fragcall++;',
        '#ifdef RR_FRAG_PROF',
        '    g_n_fragdraw++;',
        '#endif'),
    'd2_frag 计数')

rep(lines(
    '    dx = x2 - x1; dy = y2 - y1; L = sqrtf(dx * dx + dy * dy);',
    '    if (L < 0.5f) return;'),
    lines(
        '    dx = x2 - x1; dy = y2 - y1; L = sqrtf(dx * dx + dy * dy);',
        '    if (L < 0.5f) return;'),
    '（sqrt 段保持不变）')

# 在 nseg 确认后开始计时；在函数返回前累加
rep(lines(
    '    if (getenv("RR_LINE_NOSPLIT")) nseg = 1; else nseg = (int)(L / LINE_SPLIT_PX) + 1;',
    '    if (nseg > LINE_SPLIT_MAX) nseg = LINE_SPLIT_MAX;'),
    lines(
        '    if (getenv("RR_LINE_NOSPLIT")) nseg = 1; else nseg = (int)(L / LINE_SPLIT_PX) + 1;',
        '    if (nseg > LINE_SPLIT_MAX) nseg = LINE_SPLIT_MAX;',
        '#ifdef RR_FRAG_PROF',
        '    g_n_seg += (uint32_t)nseg;',
        '#endif'),
    '段计数')

rep(lines(
    'static void emit_cell(const D2Cell* cell, float cx, float cy, float a, float b, float c, float d,',
    '                      int alpha, int afop, int solid_color)',
    '{'),
    lines(
        '#ifdef RR_FRAG_PROF',
        'uint32_t g_n_seg, g_t_line, g_t_ec;',
        '#endif',
        'static void emit_cell(const D2Cell* cell, float cx, float cy, float a, float b, float c, float d,',
        '                      int alpha, int afop, int solid_color)',
        '{',
        '#ifdef RR_FRAG_PROF',
        '    uint32_t _te0 = d2_tick();',
        '#endif'),
    'emit_cell 定义前置（计时头）')

rep(lines(
    '    push_cmd(dd);',
    '    d2_stats.cmds++;',
    '    d2_stats.cmds_affine++;',
    '    d2_stats.px_bbox += (long)bw * bh;'),
    lines(
        '    push_cmd(dd);',
        '    d2_stats.cmds++;',
        '    d2_stats.cmds_affine++;',
        '    d2_stats.px_bbox += (long)bw * bh;',
        '#ifdef RR_FRAG_PROF',
        '    g_t_ec += d2_tick() - _te0;',
        '#endif'),
    'emit_cell 计时尾')
io.open(P, 'w', encoding='utf-8', newline='').write(s)

# ---------------- frame_sim.c ----------------
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else NL

rep(lines('static int g_shot_req = 0;          /* \'P\' 触发：原样 dump 当前显示帧 */'),
    lines('static int g_shot_req = 0;          /* \'P\' 触发：原样 dump 当前显示帧 */',
          'static int g_kill_req = 0;          /* \'k\' 触发：立刻 destroyBoss（爆炸压测） */'),
    'g_kill_req')

rep(lines("                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */"),
    lines("                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */",
          "                else if (ch == 'k' || ch == 'K') g_kill_req = 1;   /* 爆炸压测：立刻打爆 boss */"),
    "UART 'k'")

rep(lines('        g_sec_t = blit2_hal_tick();' + '   /* 本逻辑步基准：帧间的 render/submit/present 不算进来 */'),
    lines('        g_sec_t = blit2_hal_tick();' + '   /* 本逻辑步基准：帧间的 render/submit/present 不算进来 */',
          '        if (g_kill_req) { g_kill_req = 0; destroyBoss(); }'),
    "'k' 触发点")

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
