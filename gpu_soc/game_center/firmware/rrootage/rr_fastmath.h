/* rr_fastmath.h — 线段/三角形路径上的宽整数运算，用硬件双精度单元做等价实现。
 *
 * 背景：emit_line_c 原来每条线要 4 次 __divdi3（32 轮软件除法、每次约 300 周期）
 * 加一次 32 轮位循环开方；爆炸帧每帧几百条碎片线，仅这一项就是毫秒级，是
 * "boss 弹幕/爆炸时卡"的直接来源。板上有硬件双精度单元，下面两个函数在
 * 各自文档化的取值范围内与整数实现逐位一致；tests/test_rr_fastmath.c 用
 * 随机输入逐一复核（含边界与退化情形）。
 */
#ifndef RR_FASTMATH_H
#define RR_FASTMATH_H
#include <stdint.h>

/* The unified SoC deliberately ships a SINGLE-precision FPU (no D extension:
 * the double unit cost 4,661 LE and fixed-point is a rule of the architecture).
 * These helpers therefore have integer implementations that are bit-identical
 * to the hardware-double ones within their documented ranges; the double asm
 * stays available for builds that do have the D extension. */
#if defined(__riscv_flen) && (__riscv_flen >= 64)
#define RR_HAS_HW_DOUBLE 1
#endif
static inline uint64_t rr_isqrt64_ref(uint64_t x);   /* defined below */

#ifdef RR_HAS_HW_DOUBLE
static inline double d2_sqrt_d(double x)
{
    double r;
    __asm__("fsqrt.d %0,%1" : "=f"(r) : "f"(x));
    return r;
}
#else
/* no hardware double: exact integer square root (only the diagnostic benchmark
 * calls this with a non-integer input, where floor() is acceptable) */
static inline double d2_sqrt_d(double x)
{
    if (x <= 0.0) return 0.0;
    return (double)rr_isqrt64_ref((uint64_t)x);
}
#endif

static inline uint64_t rr_isqrt64_ref(uint64_t x);   /* 定义在文件末尾 */

/* floor(sqrt(x))。x < 2^54 时走硬件双精度：转换误差 ≤ 1 ulp、fsqrt.d 正确
 * 舍入，再用整数乘法做两步校正取回精确值（r ≤ 2^27，r*r 放得进 64 位）。
 * 更长的线段（端点可以远在屏外，出屏剔除只挡"整条线都在屏外"）退回位循环，
 * 那条路径本来就精确。 */
static inline uint32_t d2_isqrt64(uint64_t x)
{
    uint32_t r;
#ifndef RR_HAS_HW_DOUBLE
    (void)r;
    return (uint32_t)rr_isqrt64_ref(x);      /* exact, no double unit needed */
#else
    if (x >= ((uint64_t)1 << 54)) return (uint32_t)rr_isqrt64_ref(x);
    r = (uint32_t)d2_sqrt_d((double)x);
    while (r && (uint64_t)r * r > x) r--;
    while ((uint64_t)(r + 1) * (r + 1) <= x) r++;
    return r;
#endif
}

/* n/d 向零取整后按 int32 回绕 —— 与原实现 (int32_t)((int64_t)n/d) 完全一致。
 * 要求 n 在 double 里精确、|n| < 2^53、d != 0。
 * 证明：设 v=n/d 为精确有理数、r=fl(v)，则 |r-v| ≤ |v|·2^-53 =
 * (|n|/d)·2^-53 < 1/d；而 v 到截断方向整数的距离 ≥ 1/d，所以不可能跨过
 * 整数边界；v 本身是整数时 IEEE 除法精确返回它。因此 (int64_t)r 与整数
 * 商逐位相同，再转 int32 就是同一个回绕值（近退化三角形的 inv_det 会走到
 * 这里，原实现同样是回绕而不是饱和）。 */
static inline int32_t d2_div_d(double n, int32_t d)
{
#ifndef RR_HAS_HW_DOUBLE
    /* n is exact in a double (|n| < 2^53) and the proof above shows the double
       quotient equals the integer quotient, so integer division is identical -
       and avoids a soft-float divide per line fragment. */
    return (int32_t)((int64_t)n / (int64_t)d);
#else
    return (int32_t)(int64_t)(n / (double)d);
#endif
}

/* 参考实现（整数版），仅供主机回归比对。 */
static inline uint64_t rr_isqrt64_ref(uint64_t x)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > x) bit >>= 2;
    for (; bit; bit >>= 2) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
    }
    return r;
}

#endif /* RR_FASTMATH_H */
