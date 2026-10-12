/* test_soa.c — SoA/dense/motion/drawlist 宿主自测 */
#include "bullet_soa.h"
#include "motion.h"
#include "drawlist.h"
#include "collide.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

static int fails;

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("ok   %s\n", msg); } \
} while (0)

static uint64_t hash_draw(const DrawList* dl)
{
    uint64_t h = 1469598103934665603ULL;
    int32_t i;
    for (i = 0; i < dl->n; i++) {
        const DrawItem* d = &dl->items[i];
        h = (h ^ (uint64_t)(uint32_t)d->sx) * 1099511628211ULL;
        h = (h ^ (uint64_t)(uint32_t)d->sy) * 1099511628211ULL;
        h = (h ^ (uint64_t)(uint32_t)d->ang) * 1099511628211ULL;
        h = (h ^ (uint64_t)d->shape) * 1099511628211ULL;
        h = (h ^ (uint64_t)d->color) * 1099511628211ULL;
    }
    return h;
}

int main(void)
{
    BulletSoa soa;
    DrawList dl;
    StShip ship;
    StMotionStat ms;
    float nominal[ST_BULLET_TYPES] = { 0.4f, 0.36f, 0.3f };
    int i, n0, nf;
    uint64_t h1, h2;

    st_init_tables();
    st_soa_init(&soa);
    memset(&ship, 0, sizeof(ship));
    ship.x = 0;
    ship.y = 20000;
    ship.invCnt = 0x3fffffff;
    ship.lives = 99;

    /* 1) dense spawn/kill */
    for (i = 0; i < 100; i++) {
        SpawnReq r;
        memset(&r, 0, sizeof(r));
        r.x = (i - 50) * 1000;
        r.y = -10000;
        r.d = 256; /* 90°：sctbl 非零，必有位移 */
        r.spd = 100;
        r.xRev = 1;
        r.speedRank = FIX_ONE;
        r.shape = 2;
        r.size_f = 0.36f;
        r.kind = 2;
        st_soa_spawn_from(&soa, &r);
    }
    n0 = soa.n_live;
    CHECK(n0 == 100, "spawn 100 live");
    st_soa_kill(&soa, soa.live_idx[0]);
    CHECK(soa.n_live == 99, "kill dense 99");
    CHECK(soa.n_free == ST_MAX_BODY - 99, "free stack");

    /* 2) motion 一步：全部 +mx */
    nf = st_motion_step(&soa, &ship, 0, 180, 0, &ms);
    CHECK(nf == soa.n_live, "motion live==n");
    CHECK(ms.n_moved == 99, "moved 99");
    CHECK(soa.x[soa.live_idx[0]] != soa.px[soa.live_idx[0]], "position advanced");

    /* 3) ang 与 get_deg(0,0)=512 → 1023-512=511 在未动时；动后为 1023-get_deg(mx,my) */
    {
        int sl = soa.live_idx[0];
        int dx = soa.x[sl] - soa.px[sl];
        int dy = soa.y[sl] - soa.py[sl];
        CHECK(soa.ang[sl] == 1023 - st_get_deg(dx, dy), "cached ang");
    }

    /* 4) drawlist 整数坐标 */
    st_drawlist_build(&soa, &dl, nominal);
    CHECK(dl.n == soa.n_live, "drawlist size");
    {
        int sl = soa.live_idx[0];
        s16p16_t sx = st_w2sx16(soa.x[sl]);
        CHECK(dl.items[0].sx == sx, "sx16 match");
        /* x=0 → sx = 320*65536 */
        CHECK(st_w2sx16(0) == (s16p16_t)(320 << 16), "sx origin 320");
        CHECK(st_w2sy16(0) == (s16p16_t)(240 << 16), "sy origin 240");
    }

    /* 5) 碰撞：弹压到自机上，inv 吃弹不掉命 */
    {
        SpawnReq r;
        memset(&r, 0, sizeof(r));
        r.x = ship.x; r.y = ship.y;
        r.d = 512; r.spd = 0;
        r.xRev = 1; r.speedRank = FIX_ONE;
        r.size_f = 0.3f; r.kind = 2; r.shape = 2;
        st_soa_spawn_from(&soa, &r);
        nf = st_motion_step(&soa, &ship, 0, 180, 0, &ms);
        CHECK(ms.n_hit >= 1, "hit eats bullet");
        CHECK(ship.lives == 99, "invuln keeps lives");
        (void)nf;
    }

    /* 6) 同场景两次 build 哈希稳定 */
    st_soa_init(&soa);
    memset(&ship, 0, sizeof(ship));
    ship.x = 0; ship.y = 20000; ship.invCnt = 0x3fffffff; ship.lives = 99;
    for (i = 0; i < 200; i++) {
        SpawnReq r;
        memset(&r, 0, sizeof(r));
        r.x = (i % 50) * 2000 - 50000;
        r.y = -20000 + (i / 50) * 1000;
        r.d = (i * 37) & 1023;
        r.spd = 80 + (i & 31);
        r.xRev = (i & 1) ? -1 : 1;
        r.speedRank = FIX_ONE;
        r.shape = (u8)(i % 3);
        r.size_f = 0.3f + 0.02f * (i % 4);
        r.kind = 2;
        st_soa_spawn_from(&soa, &r);
    }
    for (i = 0; i < 30; i++) st_motion_step(&soa, &ship, 0, 180, 0, &ms);
    st_drawlist_build(&soa, &dl, nominal);
    h1 = hash_draw(&dl);
    st_soa_init(&soa);
    memset(&ship, 0, sizeof(ship));
    ship.x = 0; ship.y = 20000; ship.invCnt = 0x3fffffff; ship.lives = 99;
    for (i = 0; i < 200; i++) {
        SpawnReq r;
        memset(&r, 0, sizeof(r));
        r.x = (i % 50) * 2000 - 50000;
        r.y = -20000 + (i / 50) * 1000;
        r.d = (i * 37) & 1023;
        r.spd = 80 + (i & 31);
        r.xRev = (i & 1) ? -1 : 1;
        r.speedRank = FIX_ONE;
        r.shape = (u8)(i % 3);
        r.size_f = 0.3f + 0.02f * (i % 4);
        r.kind = 2;
        st_soa_spawn_from(&soa, &r);
    }
    for (i = 0; i < 30; i++) st_motion_step(&soa, &ship, 0, 180, 0, &ms);
    st_drawlist_build(&soa, &dl, nominal);
    h2 = hash_draw(&dl);
    CHECK(h1 == h2, "draw hash reproducible");
    printf("hash=%016llx n=%d\n", (unsigned long long)h1, dl.n);

    if (fails) {
        printf("FAILED %d\n", fails);
        return 1;
    }
    printf("stream test_soa PASS\n");
    return 0;
}
