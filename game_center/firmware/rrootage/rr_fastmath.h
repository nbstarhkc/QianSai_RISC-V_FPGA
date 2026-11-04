/* rr_fastmath.h - wide integer helpers for line and triangle rasterization.
 *
 * emit_line_fx performs four 64/32 divisions and one 64-bit square root per line.
 * Explosion frames can contain hundreds of fragment lines, so these operations
 * stay in pure integer code and do not require a floating-point unit.
 */
#ifndef RR_FASTMATH_H
#define RR_FASTMATH_H
#include <stdint.h>

static inline uint64_t rr_isqrt64_ref(uint64_t x);   /* 定义在文件末尾 */

/* floor(sqrt(x)), implemented by the restoring bit loop below. */
static inline uint32_t d2_isqrt64(uint64_t x)
{
    return (uint32_t)rr_isqrt64_ref(x);
}

/* n/d truncated toward zero, then wrapped to int32. d must be non-zero. */
static inline int32_t d2_div_d(int64_t n, int32_t d)
{
    if (d == 0) return 0;
    return (int32_t)(n / (int64_t)d);
}

/* Restoring integer square root used by d2_isqrt64(). */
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
