# -*- coding: utf-8 -*-
"""性能归因测量：给定点数学调用加计数器，看密集弹幕时到底是谁在吃时间。

rr_wide.h 里 rr_fix_mul / rr_fix_div / rr_u128_div64 / rr_isqrt64 / rr_grad_q112
加调用计数（-DRR_WIDE_PROF 才编进去），frame_sim.c 板端每 32 帧打印一次"每帧调用次数"。
"""
import io

BS = chr(92)
LF = '\n'

# ---------- rr_wide.h ----------
p = 'sim/rr_wide.h'
s = io.open(p, encoding='utf-8', newline='').read()


def rep(old, new, label):
    global s
    o, n = old.replace('\n', LF), new.replace('\n', LF)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep("""typedef struct { uint64_t hi, lo; } rr_u128v;""",
    """typedef struct { uint64_t hi, lo; } rr_u128v;

#ifdef RR_WIDE_PROF
/* 性能归因：板端每帧打印这些计数（单位=次/帧），用来看定点数学的调用量 */
extern uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
#define RW_CNT(x) do { g_rw_##x++; } while (0)
#else
#define RW_CNT(x) do { } while (0)
#endif""", 'rr_wide.h 计数器声明')

rep("""static inline uint64_t rr_u128_div64(rr_u128v n, uint64_t d, rr_u128v* rem)
{
    rr_u128v q = { 0, 0 };""",
    """static inline uint64_t rr_u128_div64(rr_u128v n, uint64_t d, rr_u128v* rem)
{
    rr_u128v q = { 0, 0 };
    RW_CNT(udiv);""", 'rr_u128_div64 计数')

rep("""static inline int64_t rr_fix_mul(int64_t a, int64_t b)
{
    int neg""",
    """static inline int64_t rr_fix_mul(int64_t a, int64_t b)
{
    int neg""", '（mul 计数占位）')

rep("""    rr_u128v p = rr_u128_mul(ua, ub);
    rr_u128v t;""",
    """    rr_u128v p = rr_u128_mul(ua, ub);
    rr_u128v t;
    RW_CNT(mul);""", 'rr_fix_mul 计数')

rep("""    if (b == 0) return 0;
    neg = ((a < 0) != (b < 0));
    ua = (uint64_t)(a < 0 ? -a : a);
    ub = (uint64_t)(b < 0 ? -b : b);
    n = rr_u128_mul(ua, (uint64_t)1 << 48);           /* a << 48 */""",
    """    if (b == 0) return 0;
    RW_CNT(div);
    neg = ((a < 0) != (b < 0));
    ua = (uint64_t)(a < 0 ? -a : a);
    ub = (uint64_t)(b < 0 ? -b : b);
    n = rr_u128_mul(ua, (uint64_t)1 << 48);           /* a << 48 */""", 'rr_fix_div 计数')

rep("""static inline uint64_t rr_isqrt64(uint64_t x)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;""",
    """static inline uint64_t rr_isqrt64(uint64_t x)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    RW_CNT(isqrt);""", 'isqrt 计数')

rep("""    if (udx == 0) return 0;
    n.lo = 0;""",
    """    if (udx == 0) return 0;
    RW_CNT(grad);
    n.lo = 0;""", 'grad 计数')

rep("""/* floor(sqrt(x))，x 为 64 位无符号 */""",
    """/* caller 侧计数器（rr_grad_q112 在 gap 里被调） */
/* floor(sqrt(x))，x 为 64 位无符号 */""", '注释占位')

io.open(p, 'w', encoding='utf-8', newline='').write(s)

# ---------- frame_sim.c：定义 + 打印 ----------
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()

rep("""uint32_t g_sec[16];""",
    """#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
#endif
uint32_t g_sec[16];""", 'frame_sim.c 计数器定义')

rep("""            rr_printf("[rr]  upd sec us: ship %u boss %u foe %u frag %u bg %u menu %u  (每帧, N=%u步/帧)""" + BS + """n",
                      (unsigned)(g_sec[8] / (100u * nwin)), (unsigned)(g_sec[9] / (100u * nwin)),
                      (unsigned)(g_sec[10] / (100u * nwin)), (unsigned)(g_sec[11] / (100u * nwin)),
                      (unsigned)(g_sec[12] / (100u * nwin)), (unsigned)(g_sec[13] / (100u * nwin)),
                      (unsigned)(g_sec[14] / (100u * nwin)));""",
    """            rr_printf("[rr]  upd sec us: ship %u boss %u foe %u frag %u bg %u menu %u  (每帧, N=%u步/帧)""" + BS + """n",
                      (unsigned)(g_sec[8] / (100u * nwin)), (unsigned)(g_sec[9] / (100u * nwin)),
                      (unsigned)(g_sec[10] / (100u * nwin)), (unsigned)(g_sec[11] / (100u * nwin)),
                      (unsigned)(g_sec[12] / (100u * nwin)), (unsigned)(g_sec[13] / (100u * nwin)),
                      (unsigned)(g_sec[14] / (100u * nwin)));
#ifdef RR_WIDE_PROF
            rr_printf("[rr]  fixmath/帧: mul %u div %u u128div %u isqrt %u grad %u""" + BS + """n",
                      (unsigned)(g_rw_mul / nwin), (unsigned)(g_rw_div / nwin),
                      (unsigned)(g_rw_udiv / nwin), (unsigned)(g_rw_isqrt / nwin),
                      (unsigned)(g_rw_grad / nwin));
            g_rw_mul = g_rw_div = g_rw_udiv = g_rw_isqrt = g_rw_grad = 0u;
#endif""", 'frame_sim.c 打印计数')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
