/* rr_bench_soa.c — 与 rr_bench 同负载形态的 SoA 固定场景（宿主）
 * 12 发射源、自机钉死、600 步；输出 nf 剖面 + FNV（可与板端 RRBN.hash 对照负载形态）。
 */
#include "bullet_soa.h"
#include "motion.h"
#include "drawlist.h"
#include "emit.h"
#include "foe_soa.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static double now_s(void)
{
#ifdef _WIN32
    return (double)clock() / (double)CLOCKS_PER_SEC;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

static uint64_t s_hash = 1469598103934665603ULL;
static void bh(uint64_t v) { s_hash = (s_hash ^ v) * 1099511628211ULL; }

/* 与 rr_bench.c 相同的 12 电池位置 */
static const int k_bx[12] = {
    -14000, -7000, 0, 7000, 14000, -18000,
    18000, -10000, 10000, -3500, 3500, 0
};
static const int k_by[12] = {
    -20000, -24000, -28000, -24000, -20000, -16000,
    -16000, -30000, -30000, -34000, -34000, -36000
};

int main(void)
{
    BulletSoa soa;
    DrawList dl;
    StShip ship;
    StMotionStat ms;
    EmitSys em;
    float nominal[3] = { 0.4f, 0.36f, 0.3f };
    int i, step, nf;
    double t0, t1, sum_mv = 0, sum_dl = 0;
    uint32_t nf_sum = 0, nf_mx = 0;
    const int STEPS = 600; /* RR_BENCH_STEPS */

    st_init_tables();
    st_soa_init(&soa);
    st_emit_init(&em);
    st_rand_seed(&em, 0xC0FFEE01u); /* 与 rr_bench foe_srand_msvc 同 seed */
    memset(&ship, 0, sizeof(ship));
    ship.x = 0;
    ship.y = (480 << 8) / 5 * 3;   /* 与 rr_bench ship.y 同式 */
    ship.invCnt = 0x3fffffff;
    ship.lives = 99;

    for (i = 0; i < 12; i++) {
        Emitter proto;
        memset(&proto, 0, sizeof(proto));
        proto.live = 1;
        proto.slot = -1;
        proto.x = k_bx[i];
        proto.y = k_by[i];
        proto.fire_ways = 24;
        proto.fire_period = 8;
        proto.base_aim = 512;
        proto.shape = (uint8_t)(i % 3);
        proto.color = (uint8_t)(i & 3);
        proto.size_f = 0.36f;
        proto.speedRank = FIX_ONE;
        proto.xRev = (i & 1) ? -1 : 1;
        st_emit_add(&em, &proto);
        bh((uint64_t)(uint32_t)k_bx[i]);
        bh((uint64_t)(uint32_t)k_by[i]);
    }

    for (step = 0; step < STEPS; step++) {
        st_emit_step(&em, &soa, step);
        t0 = now_s();
        nf = st_motion_step(&soa, &ship, 0, 180, 0, &ms);
        t1 = now_s();
        sum_mv += t1 - t0;
        t0 = now_s();
        st_drawlist_build(&soa, &dl, nominal);
        t1 = now_s();
        sum_dl += t1 - t0;
        nf_sum += (uint32_t)nf;
        if ((uint32_t)nf > nf_mx) nf_mx = (uint32_t)nf;
        bh((uint64_t)(uint32_t)nf);
        bh((uint64_t)(uint32_t)dl.n);
    }

    printf("RRBN-SOA steps=%d nf_p50=%u nf_mx=%u draw_n=%d\n",
           STEPS, nf_sum / STEPS, nf_mx, dl.n);
    printf("motion  us/step=%.2f  drawlst us/step=%.2f\n",
           sum_mv / STEPS * 1e6, sum_dl / STEPS * 1e6);
    printf("hash=%08x%08x\n", (unsigned)(s_hash >> 32), (unsigned)s_hash);
    printf("NOTE load shape matches rr_bench positions; hash is SoA-side shape only\n");
    return 0;
}
