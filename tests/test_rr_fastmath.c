/* Verify the integer wide helpers against the reference bit-for-bit.
   Mirrors the ranges the rRootage line/triangle path can produce. */
#define RR_HOST_TEST
#include "../game_center/firmware/rrootage/rr_fastmath.h"

#include <stdio.h>
#include <stdlib.h>

static uint64_t rng_state = 0x243f6a8885a308d3ULL;
static uint64_t rnd(void)
{
    rng_state = rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return rng_state >> 1;
}

int main(void)
{
    unsigned i;
    unsigned bad_isqrt = 0, bad_div = 0;

    /* isqrt: exhaustive over small x plus random values up to 2^54-1. */
    for (i = 0; i < 70000u; i++) {
        uint64_t x = i;
        uint32_t got = d2_isqrt64(x);
        uint64_t want = rr_isqrt64_ref(x);
        if (got != want) { printf("isqrt small x=%llu got=%u want=%llu\n",
                                  (unsigned long long)x, got, (unsigned long long)want); if (++bad_isqrt > 4) return 1; }
    }
    for (i = 0; i < 400000u; i++) {
        uint64_t x = rnd() % ((uint64_t)1 << 54);
        uint32_t got = d2_isqrt64(x);
        uint64_t want = rr_isqrt64_ref(x);
        if (got != want) { printf("isqrt x=%llu got=%u want=%llu\n",
                                  (unsigned long long)x, got, (unsigned long long)want); if (++bad_isqrt > 4) return 1; }
    }
    /* perfect squares and their neighbours */
    for (i = 1; i < 20000u; i++) {
        uint64_t r = (uint64_t)i * i;
        uint64_t cand[3];
        unsigned k;
        cand[0] = r; cand[1] = r - 1; cand[2] = r + 1;
        for (k = 0; k < 3; k++) {
            uint64_t x = cand[k];
            if (d2_isqrt64(x) != rr_isqrt64_ref(x)) {
                printf("isqrt square-neighbour x=%llu got=%u want=%llu\n", (unsigned long long)x,
                       d2_isqrt64(x), (unsigned long long)rr_isqrt64_ref(x));
                if (++bad_isqrt > 4) return 1;
            }
        }
    }

    /* div: same shapes as the line path (|n| <= 2^42, 2^15 <= d <= 2^27),
       plus the triangle path's 2^32/det with det down to +-1. */
    for (i = 0; i < 400000u; i++) {
        int64_t n = (int64_t)(rnd() % ((uint64_t)1 << 43)) - (int64_t)((uint64_t)1 << 42);
        int32_t d = (int32_t)(1u + rnd() % ((1u << 27) - 1u));
        int32_t got = d2_div_d((int64_t)n, d);
        int32_t want = (int32_t)(n / d);
        if (got != want) { printf("div n=%lld d=%d got=%d want=%d\n",
                                  (long long)n, d, got, want); if (++bad_div > 4) return 1; }
    }
    for (i = 0; i < 200000u; i++) {
        int32_t det = (int32_t)(rnd() % 2000001u) - 1000000;
        if (det == 0) det = 1;
        int32_t got = d2_div_d((int64_t)1 << 32, det);
        int32_t want = (int32_t)(((int64_t)1 << 32) / det);
        if (got != want) { printf("invdet det=%d got=%d want=%d\n", det, got, want); if (++bad_div > 4) return 1; }
    }
    for (i = 0; i < 200000u; i++) {
        int32_t dxf = (int32_t)(rnd() % 90000001u) - 45000000;   /* +-680 px in s16.16 */
        int32_t Lf = (int32_t)(32768u + rnd() % 46000000u);
        int32_t got = d2_div_d((int64_t)dxf * 65536, Lf);
        int32_t want = (int32_t)(((int64_t)dxf * 65536) / Lf);
        if (got != want) { printf("uxf dxf=%d Lf=%d got=%d want=%d\n", dxf, Lf, got, want); if (++bad_div > 4) return 1; }
    }
    /* kf / invkf: D2_PX_FIX = (int32_t)(D2_PX*65536.0f) = 2531485. The multiply
       by a reciprocal used to be used here and was off by one whenever Lf was an
       exact multiple of the constant, so this case is pinned explicitly. */
    for (i = 0; i < 200000u; i++) {
        int32_t Lf = (int32_t)(32768u + rnd() % 46000000u);
        int32_t kf = d2_div_d((int64_t)Lf * 65536, 2531485);
        int32_t wkf = (int32_t)(((int64_t)Lf << 16) / 2531485);
        int32_t ikf = d2_div_d((int64_t)2531485 * 65536, Lf);
        int32_t wikf = (int32_t)(((int64_t)2531485 << 16) / Lf);
        if (kf != wkf || ikf != wikf) {
            printf("kf Lf=%d kf=%d/%d invkf=%d/%d\n", Lf, kf, wkf, ikf, wikf);
            if (++bad_div > 4) return 1;
        }
    }
    {
        int32_t base = 2531485, k;
        for (k = 0; k < 5; k++) {          /* exact multiples: kf must be 65536<<k */
            int32_t Lf = (int32_t)((int64_t)base << k);
            int32_t kf = d2_div_d((int64_t)Lf * 65536, 2531485);
            int32_t wkf = (int32_t)(((int64_t)Lf << 16) / 2531485);
            int32_t ikf = d2_div_d((int64_t)2531485 * 65536, Lf);
            int32_t wikf = (int32_t)(((int64_t)2531485 << 16) / Lf);
            if (kf != wkf || ikf != wikf) {
                printf("kf exact-multiple Lf=%d kf=%d/%d invkf=%d/%d\n", Lf, kf, wkf, ikf, wikf);
                return 1;
            }
        }
    }
    if (bad_isqrt || bad_div) return 1;
    printf("rr_fastmath: isqrt/div match the integer reference on all sampled inputs PASS\n");
    return 0;
}
