/* rr_wide.h — 宽中间量（Q16.48 的乘除要 128 位）的跨端抽象。
 *
 * PC：`__int128`（GCC 64 位目标原生支持）—— 与验证过的实现一字不差；
 *     源码里的 `__int128` 只是被本头文件重命名成 rr_wide/rr_uwide，行为不变。
 * RV32：没有 `__int128`，于是
 *   - 类型退化为 `double`（53 位尾数），承接那些"小整数乘除"的用法
 *     （deg*1024/360、rand*2^48/RAND_MAX、spd*512/2^48 …）—— 这些要么精确可表示，
 *     要么离整数截断边界有 >1e-13 的相对距离；
 *   - 真正吃精度的四处（bml_f_mul / bml_f_div / lin_get 的 Q16.112 gradient /
 *     foe_f_sqrt）改走**精确整数**实现（64×64→128、128÷64、整数开方），
 *     与 PC 逐位一致 —— 这几处正是"差一位就掉一个单位"的地方
 *     （见 bml_vm.c 里 side_cracker / oval 的注释）。
 */
#ifndef RR_WIDE_H
#define RR_WIDE_H

#include <stdint.h>

/* floor(sqrt(x))，x 为 64 位无符号。两端共用（线段长度等整数几何）。 */
/* floor(sqrt(x))，x 为 64 位无符号 */
static inline uint64_t rr_isqrt64(uint64_t x)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > x) bit >>= 2;
    for (; bit; bit >>= 2) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
    }
    return r;
}

#ifdef RR_BOARD

typedef double rr_wide;
typedef double rr_uwide;

typedef struct { uint64_t hi, lo; } rr_u128v;

#ifdef RR_WIDE_PROF
/* 性能归因：板端每帧打印这些计数（单位=次/帧），用来看定点数学的调用量 */
extern uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
#define RW_CNT(x) do { g_rw_##x++; } while (0)
#else
#define RW_CNT(x) do { } while (0)
#endif

static inline rr_u128v rr_u128_mul(uint64_t a, uint64_t b)
{
    uint64_t a0 = a & 0xffffffffu, a1 = a >> 32;
    uint64_t b0 = b & 0xffffffffu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
    rr_u128v r;
    r.lo = (mid << 32) | (p00 & 0xffffffffu);
    r.hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return r;
}

/* n / d（d != 0）的商（低 64 位）；rem 可空。移位-相减长除法，128 轮。 */
static inline uint64_t rr_u128_div64(rr_u128v n, uint64_t d, rr_u128v* rem)
{
    if(!n.hi){if(rem){rem->hi=0;rem->lo=n.lo%d;}return n.lo/d;}
    if(!(d&(d-1))){
        unsigned shift=(unsigned)__builtin_ctzll(d);
        if(rem){rem->hi=0;rem->lo=n.lo&(d-1);}
        return shift?((n.lo>>shift)|(n.hi<<(64-shift))):n.lo;
    }
    rr_u128v q = { 0, 0 };
    RW_CNT(udiv);
    rr_u128v r = { 0, 0 };
    int i;
    for (i = 127; i >= 0; i--) {
        uint64_t in = (i >= 64) ? ((n.hi >> (i - 64)) & 1u) : ((n.lo >> i) & 1u);
        r.hi = (r.hi << 1) | (r.lo >> 63);
        r.lo = (r.lo << 1) | in;
        if (r.hi || r.lo >= d) {
            uint64_t borrow = (r.lo < d) ? 1u : 0u;
            r.lo -= d;
            r.hi -= borrow;
            if (i >= 64) q.hi |= (uint64_t)1 << (i - 64);
            else q.lo |= (uint64_t)1 << i;
        }
    }
    if (rem) *rem = r;
    return q.lo;
}

/* Q16.48 乘法，round-half-away-from-zero（= bml_f_mul 的精确实现） */
static inline int64_t rr_fix_mul(int64_t a, int64_t b)
{
    int neg = ((a < 0) != (b < 0));
    uint64_t ua = (uint64_t)(a < 0 ? -a : a);
    uint64_t ub = (uint64_t)(b < 0 ? -b : b);
    rr_u128v p;
    rr_u128v t;
    RW_CNT(mul);
    uint64_t q;
    if ((ua >> 32) == 0) {
        /* Common: one Q16.48 operand is a small integer/rank. 32x64 instead of
           the full 4-way 32-bit split (explosion frames do thousands of these). */
        uint64_t lo = (ua * (ub & 0xffffffffu));
        uint64_t hi = (ua * (ub >> 32)) + (lo >> 32);
        lo = (lo & 0xffffffffu) | ((hi & 0xffffffffu) << 32);
        hi = hi >> 32;
        p.lo = lo; p.hi = hi;
    } else if ((ub >> 32) == 0) {
        uint64_t lo = (ub * (ua & 0xffffffffu));
        uint64_t hi = (ub * (ua >> 32)) + (lo >> 32);
        lo = (lo & 0xffffffffu) | ((hi & 0xffffffffu) << 32);
        hi = hi >> 32;
        p.lo = lo; p.hi = hi;
    } else {
        p = rr_u128_mul(ua, ub);
    }
    t.lo = p.lo + ((uint64_t)1 << 47);
    t.hi = p.hi + ((t.lo < p.lo) ? 1u : 0u);
    q = (t.hi << 16) | (t.lo >> 48);
    return (int64_t)(neg ? -(int64_t)q : (int64_t)q);
}

/* Q16.48 除法，round-half-away-from-zero（= bml_f_div 的精确实现） */
static inline int64_t rr_fix_div(int64_t a, int64_t b)
{
    int neg;
    uint64_t ua, ub, q;
    rr_u128v n;
    if (b == 0) return 0;
    RW_CNT(div);
    neg = ((a < 0) != (b < 0));
    ua = (uint64_t)(a < 0 ? -a : a);
    ub = (uint64_t)(b < 0 ? -b : b);
    /* Integer divisors are common in boss/BulletML geometry. Cancel their
     * Q48 scale before division, preserving the exact half-away rounding. */
    if(!(ub&0x0000ffffffffffffULL)){
        uint64_t divisor=ub>>48;
        q=(ua+(divisor>>1))/divisor;
        return neg?-(int64_t)q:(int64_t)q;
    }
    n = rr_u128_mul(ua, (uint64_t)1 << 48);           /* a << 48 */
    {   /* + b/2（round half away） */
        uint64_t h = ub >> 1;
        n.lo += h;
        n.hi += ((n.lo < h) ? 1u : 0u);
    }
    q = rr_u128_div64(n, ub, 0);
    return (int64_t)(neg ? -(int64_t)q : (int64_t)q);
}

/* (int64)a * b / c，向零截断 */
static inline int64_t rr_mul_div(int64_t a, int64_t b, int64_t c)
{
    int neg;
    uint64_t ua, ub, uc, q;
    if (c == 0) return 0;
    neg = ((a < 0) != (b < 0)) != (c < 0);
    ua = (uint64_t)(a < 0 ? -a : a);
    ub = (uint64_t)(b < 0 ? -b : b);
    uc = (uint64_t)(c < 0 ? -c : c);
    q = rr_u128_div64(rr_u128_mul(ua, ub), uc, 0);
    return (int64_t)(neg ? -(int64_t)q : (int64_t)q);
}

/* (dy << 64) / dx，向零截断（lin_get 的 Q16.112 gradient） */
static inline int64_t rr_grad_q112(int64_t dy, int64_t dx)
{
    int neg = ((dy < 0) != (dx < 0));
    uint64_t udy = (uint64_t)(dy < 0 ? -dy : dy);
    uint64_t udx = (uint64_t)(dx < 0 ? -dx : dx);
    rr_u128v n;
    if (udx == 0) return 0;
    RW_CNT(grad);
    n.lo = 0;
    n.hi = udy;
    return (int64_t)(neg ? -(int64_t)rr_u128_div64(n, udx, 0)
                         : (int64_t)rr_u128_div64(n, udx, 0));
}

/* caller 侧计数器（rr_grad_q112 在 gap 里被调） */

/* ---- QMTH APB leaf (rtl/qmath.v) : optional accel for bml_f_mul/div ----
 *
 * 宿主测试（tests/test_rrootage.c）也定义 RR_BOARD —— 它要的是板端的定点语义，
 * 但进程里没有 APB，读下面这段 MMIO 会直接 SEGV，所以 RR_HOST_TEST 下整个叶子
 * 退化成"不存在"：bml_f_mul/bml_f_div 于是走软件实现，那正是宿主测试要验的
 * 参考路径（QMTH 与它逐位一致，由板端 qmth_selftest 负责证）。
 * RR_NO_QMTH（build_firmware 的同名环境变量）同样把叶子编掉：同一个 bit 下
 * 做 QMTH 开/关的 A/B，结果逐位相同，只差速度。 */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST) && !defined(RR_NO_QMTH)
#define RR_QMTH_LEAF 1
#endif

#ifdef RR_QMTH_LEAF
#ifndef REG
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#endif
#define QMTH(o) REG(0xF8100500u + (o))
static inline int rr_qmth_present(void)
{
    static int cached = -1;
    if (cached < 0) cached = (QMTH(0x00) == 0x31544D51u) ? 1 : 0;
    return cached;
}
static inline int64_t rr_qmth_op(int64_t a, int64_t b, uint32_t op)
{
    QMTH(0x08) = (uint32_t)a;
    QMTH(0x0c) = (uint32_t)((uint64_t)a >> 32);
    QMTH(0x10) = (uint32_t)b;
    QMTH(0x14) = (uint32_t)((uint64_t)b >> 32);
    QMTH(0x04) = op;
    while (QMTH(0x18) & 1u) { }
    {
        uint32_t lo = QMTH(0x1c);
        uint32_t hi = QMTH(0x20);
        return (int64_t)(((uint64_t)hi << 32) | lo);
    }
}

#else  /* 宿主测试：没有 APB */

static inline int rr_qmth_present(void) { return 0; }
static inline int64_t rr_qmth_op(int64_t a, int64_t b, uint32_t op)
{
    (void)a; (void)b; (void)op;
    return 0;
}

#endif /* RR_QMTH_LEAF */

/* ---- QMC1 CFU leaf (rtl/qmath_cf.v) : same kernel, no APB tax ----
 *
 * 顶层把 CFU 端口按 funct3 路由：0..3 -> sprite_ctor（SPC1），4..7 -> qmath_cf。
 * 每次 mul = 2 条 SET + 1 条 MUL(2 拍流水) + 2 条 READ ≈ 7 拍（APB 版 82 拍）；
 * 每次 div = 2 条 SET + 1 条 DIV(128 拍循环) + 2 条 READ ≈ 133 拍（APB 版 283）。
 * 内核从 qmath.v 原样移植，逐位一致性由板端 selftest 三方对照（软件/APB/CFU）
 * 保证。**依赖新位流（含 QMC1 路由）**：SPC1-only 旧位流对 funct3>=4 不应答会
 * 挂死探测 —— 固化必须位流+固件同时更新（flash_image.py --configuration）。
 * RR_NO_QCF=1 可整体编掉（回退臂）。 */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST) && !defined(RR_NO_QCF)
#define RR_QCF_LEAF 1
#endif

#ifdef RR_QCF_LEAF
#define RR_CFU(f3, f7, a, b) ({ uint32_t _rd; \
    __asm__ volatile(".insn r 0x0b, " #f3 ", " #f7 ", %0, %1, %2" \
                     : "=r"(_rd) : "r"((uint32_t)(a)), "r"((uint32_t)(b))); _rd; })

/* funct3-only semantics (f7 low bits are untrustworthy on this netlist, see
 * rtl/qmath_cf.v header): 4=SET-a 5=SET-b 6=MUL(responds lo) 7=DIV(responds
 * lo); f7=15 turns 6 into the "QMC1" signature probe and 7 into a hi read. */
static inline int rr_qcf_present(void)
{
    static int cached = -1;
    if (cached < 0) cached = (RR_CFU(6, 15, 0, 0) == 0x31434D51u) ? 1 : 0;
    return cached;
}
static inline int64_t rr_qcf_mul(int64_t a, int64_t b)
{
    RR_CFU(4, 0, (uint32_t)a, (uint32_t)((uint64_t)a >> 32));
    RR_CFU(5, 0, (uint32_t)b, (uint32_t)((uint64_t)b >> 32));
    uint32_t lo = RR_CFU(6, 0, 0, 0);       /* 2-cycle pipe; blocks CPU */
    uint32_t hi = RR_CFU(7, 15, 0, 0);      /* read result hi */
    return (int64_t)(((uint64_t)hi << 32) | lo);
}
static inline int64_t rr_qcf_div(int64_t a, int64_t b)
{
    RR_CFU(4, 0, (uint32_t)a, (uint32_t)((uint64_t)a >> 32));
    RR_CFU(5, 0, (uint32_t)b, (uint32_t)((uint64_t)b >> 32));
    uint32_t lo = RR_CFU(7, 0, 0, 0);       /* 128-cycle loop; blocks CPU */
    uint32_t hi = RR_CFU(7, 15, 0, 0);      /* read result hi */
    return (int64_t)(((uint64_t)hi << 32) | lo);
}
#else  /* 无 CFU 臂（宿主测试 / RR_NO_QCF 回退） */

static inline int rr_qcf_present(void) { return 0; }
static inline int64_t rr_qcf_mul(int64_t a, int64_t b) { (void)a; (void)b; return 0; }
static inline int64_t rr_qcf_div(int64_t a, int64_t b) { (void)a; (void)b; return 0; }

#endif /* RR_QCF_LEAF */

#else  /* PC：原样 __int128 */

typedef __int128 rr_wide;
typedef unsigned __int128 rr_uwide;

#endif /* RR_BOARD */

#endif /* RR_WIDE_H */
