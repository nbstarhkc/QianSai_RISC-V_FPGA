/* rr_fastmath.h — 线段/三角形路径上的宽整数运算（方案 C：去 double）。
 *
 * 背景：emit_line_c 每条线要 4 次 64/32 除法加一次 64 位开方；爆炸帧每帧
 * 几百条碎片线，仅这一项就是毫秒级，是"boss 弹幕/爆炸时卡"的直接来源。
 * 原实现借硬件双精度单元（fsqrt.d / 硬件 fdiv）绕开 __divdi3 和位循环；
 * 方案 C 去掉 D 扩展后改回纯整数：d2_isqrt64 走 32 轮位循环，d2_div_d 走
 * 64/32 整数除法，两者在文档化的取值范围内与原 double 实现逐位一致。
 * tests/test_rr_fastmath.c 用随机输入逐一复核（含边界与退化情形）。
 * 代价：RV32 上这两条路径是软件循环（约 160 / 300 周期），M4 需要用释放
 * 出的逻辑做 sqrt/div 加速器，否则爆炸帧会回退。
 */
#ifndef RR_FASTMATH_H
#define RR_FASTMATH_H
#include <stdint.h>

#ifdef RR_HOST_TEST
#include <math.h>
static inline double d2_sqrt_d(double x) { return sqrt(x); }
#else
static inline double d2_sqrt_d(double x)
{
    double r;
    __asm__("fsqrt.d %0,%1" : "=f"(r) : "f"(x));
    return r;
}
#endif

static inline uint64_t rr_isqrt64_ref(uint64_t x);   /* 定义在文件末尾 */

/* floor(sqrt(x))。x < 2^54 时走硬件双精度：转换误差 ≤ 1 ulp、fsqrt.d 正确
 * 舍入，再用整数乘法做两步校正取回精确值（r ≤ 2^27，r*r 放得进 64 位）。
 * 更长的线段（端点可以远在屏外，出屏剔除只挡"整条线都在屏外"）退回位循环，
 * 那条路径本来就精确。 */
static inline uint32_t d2_isqrt64(uint64_t x)
{
    return (uint32_t)rr_isqrt64_ref(x);
}

/* n/d 向零取整后按 int32 回绕 —— 与原实现 (int32_t)((int64_t)n/d) 完全一致。
 * 原先用 double 做商（|n| < 2^53 时与整数逐位相同），去 D 后改回整数。
 * d == 0 在原实现里是 inf/nan 的未定义转换；这里显式返回 0，调用方约定
 * d != 0。整数 64/32 除法在 RV32 上是 libgcc 软件循环（约 300 周期），
 * M4 的加速器要覆盖它。 */
static inline int32_t d2_div_d(int64_t n, int32_t d)
{
    if (d == 0) return 0;
    return (int32_t)(n / (int64_t)d);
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
