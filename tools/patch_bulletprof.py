# -*- coding: utf-8 -*-
"""子弹绘制归因：把每颗子弹的成本拆成
   shape  = d2_shape 里 emit_cell_ang 之前的部分（w2sx/w2sy、size/nominal、cell 查表）
   angmath= emit_cell_ang 里 push_cmd 之前的整数矩阵+bbox
   push   = push_cmd 全部（desc_problem 校验 + 20 字描述符写 DDR）
板端用 CLINT 计时（10ns/tick），-DRR_BULLET_PROF 才编入；PC 端不编。
"""
import io

CRL = chr(13) + chr(10)
BS = chr(92)

p = 'sim/draw2_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep("""/* 性能诊断计数器（每帧清一次） */
uint32_t g_n_ec, g_n_sq, g_n_line, g_n_box;""",
    """/* 性能诊断计数器（每帧清一次） */
uint32_t g_n_ec, g_n_sq, g_n_line, g_n_box;
#ifdef RR_BULLET_PROF
/* 子弹绘制归因（CLINT tick = 10ns；每帧清一次） */
uint32_t g_t_shape, g_t_angmath, g_t_push;
static inline uint32_t d2_tick(void) { return blit2_hal_tick(); }
#else
static inline uint32_t d2_tick(void) { return 0u; }
#endif""", '计数器声明')

# push_cmd 计时
rep("""static void push_cmd(const uint32_t d[20])
{
    if (blit2.desc_count >= 4096) die("descriptor ring overflow (4096 cmds/frame)");""",
    """static void push_cmd(const uint32_t d[20])
{
#ifdef RR_BULLET_PROF
    uint32_t _tp = d2_tick();
#endif
    if (blit2.desc_count >= 4096) die("descriptor ring overflow (4096 cmds/frame)");""",
    'push_cmd 计时头')

rep("""    blit2_desc_write((int)blit2.desc_count, d);
    blit2.desc_count++;
    g_cmds++;
}""",
    """    blit2_desc_write((int)blit2.desc_count, d);
    blit2.desc_count++;
    g_cmds++;
#ifdef RR_BULLET_PROF
    g_t_push += d2_tick() - _tp;
#endif
}""", 'push_cmd 计时尾')

# d2_shape：shape 段
rep("""void d2_shape(float x, float y, float size, int d, int cnt, int type, int colorIdx)
{""",
    """void d2_shape(float x, float y, float size, int d, int cnt, int type, int colorIdx)
{
#ifdef RR_BULLET_PROF
    uint32_t _ts = d2_tick();
#endif""", 'd2_shape 计时头')

rep("""    if (type < 0 || type > 7) return;   /* 越界弹型原来查不到 cell，这里同样跳过 */
    c = g_bullet_c[type][ci];
    if (!c) return;""",
    """    if (type < 0 || type > 7) return;   /* 越界弹型原来查不到 cell，这里同样跳过 */
    c = g_bullet_c[type][ci];
    if (!c) return;
#ifdef RR_BULLET_PROF
    g_t_shape += d2_tick() - _ts;
#endif""", 'd2_shape 计时尾')

# emit_cell_ang：angmath 段
rep("""    int i, x0f, y0f, x1f, y1f, x0, y0, bw, bh;
    uint32_t dd[20];
    if (!c || scale == 0.0f) return;
    g_n_ec++;""",
    """    int i, x0f, y0f, x1f, y1f, x0, y0, bw, bh;
    uint32_t dd[20];
#ifdef RR_BULLET_PROF
    uint32_t _ta = d2_tick();
#endif
    if (!c || scale == 0.0f) return;
    g_n_ec++;""", 'emit_cell_ang 计时头')

rep("""    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
    memset(dd, 0, sizeof(dd));""",
    """    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
#ifdef RR_BULLET_PROF
    g_t_angmath += d2_tick() - _ta;
#endif
    memset(dd, 0, sizeof(dd));""", 'emit_cell_ang 计时尾')

io.open(p, 'w', encoding='utf-8', newline='').write(s)

# frame_sim.c：定义 + 打印
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'

old = """#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;"""
new = """#ifdef RR_BULLET_PROF
uint32_t g_t_shape, g_t_angmath, g_t_push;
#endif
#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;"""
assert old.replace('\n', CR) in s, 'frame_sim 定义'
s = s.replace(old.replace('\n', CR), new.replace('\n', CR), 1)

old2 = """#ifdef RR_WIDE_PROF
            rr_printf("[rr]  fixmath/帧: mul %u div %u u128div %u isqrt %u grad %u""" + BS + """n","""
new2 = """#ifdef RR_BULLET_PROF
            rr_printf("[rr]  bullet prof us/帧: shape %u angmath %u push %u  (每颗 = 三者之和/弹数)""" + BS + """n",
                      (unsigned)(g_t_shape / (100u * nwin)), (unsigned)(g_t_angmath / (100u * nwin)),
                      (unsigned)(g_t_push / (100u * nwin)));
            g_t_shape = g_t_angmath = g_t_push = 0u;
#endif
#ifdef RR_WIDE_PROF
            rr_printf("[rr]  fixmath/帧: mul %u div %u u128div %u isqrt %u grad %u""" + BS + """n","""
assert old2.replace('\n', CR) in s, 'frame_sim 打印'
s = s.replace(old2.replace('\n', CR), new2.replace('\n', CR), 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
