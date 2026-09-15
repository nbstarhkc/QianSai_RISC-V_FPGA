# -*- coding: utf-8 -*-
"""板端微基准：d2_line / d2_square / emit_cell_ang 的真实每次调用代价。
放在启动校准之后（-DRR_BENCH_DRAW）。每项跑 N 次（描述符环 4096 容量，分批清）。
"""
import io

NL = chr(10)
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL

BS = chr(92)
ANCHOR = '    /* CPU/引擎并行：双描述符环交替。第 N 帧的命令在引擎还在画第 N-1 帧时就建好，'
assert ANCHOR.replace(NL, CR) in s, 'anchor'

BENCH = NL.join([
 '#ifdef RR_BENCH_DRAW',
 '    {   /* 每次调用的真实周期：分批跑，避免描述符环溢出（每批 200 条）*/',
 '        uint32_t b0, b1; int bi, k;',
 '        unsigned per = 200u;',
 '        d2_begin_frame(blit2_fb(0));',
 '        (void)k;',
 '        /* d2_line：一条骨架线 */',
 '        b0 = blit2_hal_tick();',
 '        for (bi = 0; bi < 5; bi++) {',
 '            blit2.desc_count = 0;',
 '            for (k = 0; k < (int)per; k++)',
 '                d2_line(320.0f + k, 240.0f, 0.0f, 360.0f + k, 260.0f, 0.0f, 240,240,120, 240);',
 '        }',
 '        b1 = blit2_hal_tick();',
 '        rr_printf("[rr] BENCH d2_line: %u cycle/call' + BS + 'n", (unsigned)((b1 - b0) / (per * 5u) / 10u));',
 '        /* d2_square：翼板四边形（2 个三角）*/',
 '        b0 = blit2_hal_tick();',
 '        for (bi = 0; bi < 5; bi++) {',
 '            blit2.desc_count = 0;',
 '            for (k = 0; k < (int)per; k++)',
 '                d2_square(300.0f + k, 200.0f, 0.0f, 340.0f + k, 200.0f, 0.0f,',
 '                          300.0f + k, 230.0f, 0.0f, 340.0f + k, 230.0f, 0.0f, 240,240,120);',
 '        }',
 '        b1 = blit2_hal_tick();',
 '        rr_printf("[rr] BENCH d2_square: %u cycle/call' + BS + 'n", (unsigned)((b1 - b0) / (per * 5u) / 10u));',
 '        /* d2_star：端点光晕（emit_cell_ang 整数路径）*/',
 '        b0 = blit2_hal_tick();',
 '        for (bi = 0; bi < 5; bi++) {',
 '            blit2.desc_count = 0;',
 '            for (k = 0; k < (int)per; k++)',
 '                d2_star(0, 300.0f + k, 200.0f, 0.0f, 200, 200, 200, 0.3f);',
 '        }',
 '        b1 = blit2_hal_tick();',
 '        rr_printf("[rr] BENCH d2_star: %u cycle/call' + BS + 'n", (unsigned)((b1 - b0) / (per * 5u) / 10u));',
 '        blit2.desc_count = 0;',
 '        d2_begin_frame(blit2_fb(0));',
 '    }',
 '#endif',
 '',
]).replace(NL, CR)

s = s.replace(ANCHOR.replace(NL, CR), BENCH + ANCHOR.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok: RR_BENCH_DRAW 已加入')
