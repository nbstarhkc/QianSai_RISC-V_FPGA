/* test_rr_rt.c — dense/Cmd池/emit缓存/碰撞顺序/hitset */
#include "rr_rt.h"
#include "motion.h"
#include "drawlist.h"
#include "foe_soa.h"
#include <stdio.h>
#include <string.h>

static int errors = 0;
static void check(int ok, const char* n)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", n);
    if (!ok) errors++;
}

int main(void)
{
    StLive L;
    StCmdPool P;
    StEmitCache EC;
    BulletSoa soa;
    StShip ship;
    DrawList dl;
    StHitSet hs;
    float nom[3] = { 0.4f, 0.36f, 0.3f };
    int i, a, b, cc, d, ia, ib, ic, id, sc, inv, a2, b2, cc2, d2, ia2, ib2, ic2, id2, sc2, inv2;

    st_live_init(&L);
    for (i = 0; i < 10; i++) st_live_add(&L, i * 3);
    check(L.n == 10, "dense add 10");
    st_live_del(&L, 9);
    st_live_del(&L, 0);
    check(L.n == 8, "dense del 2");
    check(!L.in[0] && !L.in[9] && L.in[3], "dense membership");

    st_cmd_pool_init(&P);
    a = st_cmd_alloc(&P);
    b = st_cmd_alloc(&P);
    check(a >= 0 && b >= 0 && a != b, "cmd alloc");
    P.slots[a].n_live_impl = 2;
    check(!st_cmd_all_end(&P, a), "cmd live");
    st_cmd_note_impl_end(&P, a);
    st_cmd_note_impl_end(&P, a);
    check(st_cmd_all_end(&P, a), "cmd all end");
    st_cmd_free(&P, a);
    check(P.slots[a].used == 0, "cmd free");

    st_emit_cache_init(&EC);
    st_emit_cache_mat(&EC, 100, 0.5f, &a, &b, &cc, &d, &ia, &ib, &ic, &id, &sc, &inv);
    check(EC.misses == 1 && EC.hits == 0, "emit miss");
    st_emit_cache_mat(&EC, 100, 0.5f, &a2, &b2, &cc2, &d2, &ia2, &ib2, &ic2, &id2, &sc2, &inv2);
    check(EC.hits == 1 && a == a2 && d == d2 && ia == ia2, "emit hit same matrix");
    check(st_ang_axis_aligned(0) && st_ang_axis_aligned(256) && !st_ang_axis_aligned(100), "axis aligned");

    st_init_tables();
    st_foe_soa_reset(&soa);
    memset(&ship, 0, sizeof(ship));
    ship.x = 0; ship.y = 0; ship.lives = 9; ship.invCnt = 0x3fffffff;
    {
        int slot = st_soa_spawn(&soa);
        soa.x[slot] = 20000; soa.y[slot] = 20000;
        soa.px[slot] = 20000; soa.py[slot] = 20000;
        soa.kind[slot] = 2;
        check(!st_ship_hit_aabb(&soa, slot, &ship), "aabb reject far");
        soa.x[slot] = 10; soa.y[slot] = 10;
        soa.px[slot] = 10; soa.py[slot] = 10;
        check(st_ship_hit_aabb(&soa, slot, &ship), "aabb near");
        check(st_ship_hit(&soa, slot, &ship), "sweep hit");
    }

    st_draw_build(&soa, &dl, nom);
    check(dl.n == 1, "draw build");

    st_hitset_clear(&hs);
    st_hitset_set(&hs, 300);
    check(st_hitset_test(&hs, 300) && !st_hitset_test(&hs, 299), "hitset");

    /* dense + motion 组合 */
    {
        StMotionStat ms;
        BulletSoa s2;
        st_soa_init(&s2);
        for (i = 0; i < 5; i++) {
            int sl = st_soa_spawn(&s2);
            s2.x[sl] = i * 100; s2.y[sl] = -50;
            s2.px[sl] = s2.x[sl]; s2.py[sl] = s2.y[sl];
            s2.d[sl] = 0; s2.spd[sl] = 10;
            s2.kind[sl] = 2;
        }
        st_motion_step(&s2, &ship, 0, 180, 0, &ms);
        check(ms.n_moved == 5, "dense motion 5");
    }

    if (errors == 0) printf("PASS: rr_rt\n");
    else printf("FAIL: %d\n", errors);
    return errors ? 1 : 0;
}
