#include "maxarch.h"
#include "max_csr.h"
#include <stdio.h>
#include <string.h>

static int errors;
static void check(int ok, const char* n)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", n);
    if (!ok) errors++;
}

static int submit_n;
static void count_submit(const MaxDraw* d, void* u)
{
    (void)d; (void)u;
    submit_n++;
}

int main(void)
{
    MaxWorld w;
    MaxDrawList dl;
    MaxEmitter em[4];
    MaxSpawn s;
    int i, n0;

    max_world_init(&w);
    memset(&s, 0, sizeof(s));
    s.d = 0; s.spd = 20; s.kind = 2; s.size_f = 0.36f; s.color = 1; s.shape = 0;
    s.speedRank = FIX_ONE;
    for (i = 0; i < 8; i++) {
        s.x = (i - 4) * 5000;
        s.y = -20000;
        check(max_spawn(&w, &s) >= 0, "spawn");
    }
    check(w.n_live == 8, "n_live 8");

    n0 = max_step(&w);
    check(n0 > 0 && w.body[w.live_idx[0]].y != -20000, "moved");

    max_draw_build(&w, &dl);
    check(dl.n == w.n_live, "draw n");
    check(dl.items[0].ang >= 0 && dl.items[0].ang < 1024, "ang range");

    submit_n = 0;
    max_draw_submit_batched(&dl, count_submit, 0);
    check(submit_n == dl.n, "batch submit all");

    /* 近身命中 */
    w.ship_x = w.body[w.live_idx[0]].x;
    w.ship_y = w.body[w.live_idx[0]].y;
    w.ship_inv = 0x3fffffff;
    max_step(&w);

    /* emitter */
    memset(em, 0, sizeof(em));
    max_emit_init(&em[0]);
    em[0].live = 1;
    em[0].x = 0; em[0].y = -10000;
    em[0].period = 8; em[0].ways = 4; em[0].aim = 512;
    em[0].size_f = 0.36f;
    check(max_emit_step(em, 1, &w, 0) == 4, "emit 4 ways");

    /* 原语 */
    check(max_dot2x16(1, 2, 3, 4) == 11, "dot2x16");
    check(max_deg(100, 0) >= 0 && max_deg(100, 0) < 1024, "max_deg");
    {
        static int ready;
        uint32_t wret = max_wait_irq((uint32_t(*)(void*))0, 0, 3);
        check(wret == 3, "wait timeout");
        (void)ready;
    }
    max_flush_line(&w);

    /* speedRank=0 必须静止；慢速计数必须能清零 */
    {
        MaxWorld w2;
        MaxSpawn s2;
        int y0, y1;
        max_world_init(&w2);
        memset(&s2, 0, sizeof(s2));
        s2.x = 0; s2.y = 0; s2.d = 0; s2.spd = 20; s2.kind = 2;
        s2.speedRank = 0; /* 静止 */
        max_spawn(&w2, &s2);
        y0 = w2.body[w2.live_idx[0]].y;
        max_step(&w2);
        y1 = w2.body[w2.live_idx[0]].y;
        check(y0 == y1, "rank0 frozen");

        max_world_init(&w2);
        s2.speedRank = FIX_ONE;
        s2.spd = 1; /* 极慢 → slow++ */
        max_spawn(&w2, &s2);
        max_step(&w2);
        max_step(&w2);
        s2.spd = 200;
        s2.y = -5000;
        max_spawn(&w2, &s2);
        max_step(&w2); /* 快弹应清 slow_cnt */
        check(w2.body[w2.live_idx[0]].slow_cnt == 0 || w2.n_live == 1, "slow reset");
    }

    if (errors == 0) printf("PASS: maxarch\n");
    else printf("FAIL: %d\n", errors);
    return errors ? 1 : 0;
}
