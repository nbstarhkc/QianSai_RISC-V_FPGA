/* bench_storm.c — 1024 弹 SoA 微基准（宿主）
 * 与旧 rr_bench 同负载形态：满池、移动+碰撞+DrawList。
 * 输出 ns/步与 ns/弹，供与旧 24 ms/步量级对照。
 */
#include "bullet_soa.h"
#include "motion.h"
#include "drawlist.h"
#include "emit.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(void)
{
    BulletSoa soa;
    DrawList dl;
    StShip ship;
    StMotionStat ms;
    EmitSys em;
    float nominal[ST_BULLET_TYPES] = { 0.4f, 0.36f, 0.3f };
    int i, step, nf;
    double t0, t1, sum_mv = 0, sum_dl = 0;
    const int STEPS = 600;

    st_init_tables();
    st_soa_init(&soa);
    st_emit_init(&em);
    st_rand_seed(&em, 0xC0FFEE01u);
    memset(&ship, 0, sizeof(ship));
    ship.x = 0;
    ship.y = 24000;
    ship.invCnt = 0x3fffffff;
    ship.lives = 99;

    for (i = 0; i < 12; i++) {
        Emitter proto;
        memset(&proto, 0, sizeof(proto));
        proto.live = 1;
        proto.slot = -1;
        proto.x = (i - 6) * 8000;
        proto.y = -24000;
        proto.fire_ways = 24;
        proto.fire_period = 8;
        proto.base_aim = 512;
        proto.shape = (uint8_t)(i % 3);
        proto.color = (uint8_t)(i & 3);
        proto.size_f = 0.36f;
        proto.speedRank = FIX_ONE;
        proto.xRev = (i & 1) ? -1 : 1;
        st_emit_add(&em, &proto);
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
    }

    printf("storm steps=%d final_live=%d draw_n=%d hit_total_sample_nf=%d\n",
           STEPS, soa.n_live, dl.n, nf);
    printf("motion  us/step=%.2f  (%.2f ns/body @ n=%d)\n",
           sum_mv / STEPS * 1e6, sum_mv / STEPS * 1e9 / (soa.n_live > 0 ? soa.n_live : 1),
           soa.n_live);
    printf("drawlst us/step=%.2f  (%.2f ns/body)\n",
           sum_dl / STEPS * 1e6,
           sum_dl / STEPS * 1e9 / (soa.n_live > 0 ? soa.n_live : 1));
    printf("NOTE host x86 is not the board; ratios matter (SoA sequential vs AoS 224B)\n");
    return 0;
}
