# -*- coding: utf-8 -*-
"""在 draw_boss_engine 内部逐类分项计时（-DRR_BOSS_PROF）：
   wing  = draw_wing_engine（d2_square 三角）
   line  = d2_line / d2_line_part（骨架）
   star  = d2_star（端点光晕）
   core  = d2_core + 其余
板端打印 us/帧。"""
import io

NL = chr(10)
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def L(*xs):
    return NL.join(xs)


def rep(old, new, label):
    global s
    o, n = old.replace(NL, CR), new.replace(NL, CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep(L('#ifdef RR_BULLET_PROF',
      'extern uint32_t g_t_shape, g_t_angmath, g_t_push;   /* 定义在 draw2_sim.c */',
      '#endif'),
    L('#ifdef RR_BULLET_PROF',
      'extern uint32_t g_t_shape, g_t_angmath, g_t_push;   /* 定义在 draw2_sim.c */',
      '#endif',
      '#ifdef RR_BOSS_PROF',
      'uint32_t g_bp_wing, g_bp_line, g_bp_star, g_bp_core;',
      'static inline uint32_t bp_tick(void) { return blit2_hal_tick(); }',
      '#define BPT(i) do { g_bp_##i += bp_tick() - bp_t0; bp_t0 = bp_tick(); } while (0)',
      '#else',
      '#define BPT(i) do { } while (0)',
      '#endif'),
    'boss prof 计数器')

# draw_wing_engine / draw_ewing_engine 计时
rep(L('static void draw_wing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
      '                             float x2, float y2, float z2, double sz)',
      '{',
      '    int i;'),
    L('static void draw_wing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
      '                             float x2, float y2, float z2, double sz)',
      '{',
      '    int i;'),
    '（wing 内部计时改为在调用处）')

rep(L('            } else if (state == ATTACKING || state == LAST_ATTACK || state == DESTROIED) {',
      '                d2_line(x1, y1, z1, x2, y2, z2, 240, 240, 120, 240);',
      '                draw_wing_engine(bt, j, x1, y1, z1, x2, y2, z2, QD(bt->wing[j].size));',
      '            }'),
    L('            } else if (state == ATTACKING || state == LAST_ATTACK || state == DESTROIED) {',
      '                d2_line(x1, y1, z1, x2, y2, z2, 240, 240, 120, 240);',
      '#ifdef RR_BOSS_PROF',
      '                { uint32_t bp_t0 = bp_tick();',
      '                draw_wing_engine(bt, j, x1, y1, z1, x2, y2, z2, QD(bt->wing[j].size));',
      '                g_bp_wing += bp_tick() - bp_t0; }',
      '#else',
      '                draw_wing_engine(bt, j, x1, y1, z1, x2, y2, z2, QD(bt->wing[j].size));',
      '#endif',
      '            }'),
    'wing 计时（ATTACKING 分支）')

rep(L('static void draw_boss_engine(void)',
      '{',
      '    int t, j, k;'),
    L('static void draw_boss_engine(void)',
      '{',
      '    int t, j, k;',
      '#ifdef RR_BOSS_PROF',
      '    uint32_t bp_t0 = bp_tick();',
      '#endif'),
    'boss 计时头')

rep(L('    d2_core(bxw, byw, boss.cnt, boss.r, boss.g, boss.b);',
      '    (void)k;',
      '}'),
    L('    d2_core(bxw, byw, boss.cnt, boss.r, boss.g, boss.b);',
      '    (void)k;',
      '#ifdef RR_BOSS_PROF',
      '    g_bp_core += bp_tick() - bp_t0;',
      '#endif',
      '}'),
    'boss 计时尾')

# 打印
rep(L('#ifdef RR_FRAG_PROF',
      '            rr_printf("[rr]  frag prof:'),
    L('#ifdef RR_BOSS_PROF',
      '            rr_printf("[rr]  boss prof us/帧: wing %u 其余(线/星/core) %u' + chr(92) + 'n",',
      '                      (unsigned)(g_bp_wing / (100u * nwin)),',
      '                      (unsigned)(g_bp_core / (100u * nwin)));',
      '            g_bp_wing = g_bp_line = g_bp_star = g_bp_core = 0u;',
      '#endif',
      '#ifdef RR_FRAG_PROF',
      '            rr_printf("[rr]  frag prof:'),
    'boss prof 打印')

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
