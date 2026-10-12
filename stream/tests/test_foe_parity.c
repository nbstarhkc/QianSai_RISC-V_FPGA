/* test_foe_parity.c — Foe 热循环公式 vs SoA motion 逐位对拍 */
#include "foe_soa.h"
#include "motion.h"
#include "drawlist.h"
#include "draw_submit.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int s_sctbl[512 + 1536 + 256 + 32];
static void init_sc(void)
{
    int i, lo = -512, hi = 1536 + 256 + 16;
    for (i = lo; i < hi; i++) {
        double a = (double)i * (6.28 / 1024.0);
        s_sctbl[i + 512] = (int)(sin(a) * 256.0);
    }
}
static int scget(int i)
{
    int idx = i + 512;
    if (idx < 0) idx = 0;
    return s_sctbl[idx];
}

/* 与 foe_sim.c foe_move_all 同式（speedRank==FIX_ONE / 通用） */
static void ref_move(int* x, int* y, int* px, int* py, int* mx, int* my,
                     int d, int spd, int vx, int vy, int xRev, fix_t rank)
{
    int mx0 = (scget(d) * spd) >> 8;
    int my0 = -((scget(d + 256) * spd) >> 8);
    int mxi, myi;
    *px = *x; *py = *y;
    if (rank == FIX_ONE) { mxi = mx0 + vx; myi = my0 + vy; }
    else if (rank == 0)  { mxi = 0; myi = 0; }
    else {
        mxi = (int)(((fix_t)(mx0 + vx) * rank) / FIX_ONE);
        myi = (int)(((fix_t)(my0 + vy) * rank) / FIX_ONE);
    }
    *mx = mxi * xRev; *my = myi;
    *x += *mx; *y += *my;
}

static int errors = 0;
static void check(int ok, const char* name)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    if (!ok) errors++;
}

int main(void)
{
    BulletSoa soa;
    FoeHot hot[8];
    uint8_t live[8];
    StShip ship;
    StMotionStat ms;
    DrawList dl;
    float nominal[3] = { 0.4f, 0.36f, 0.3f };
    int i, rx, ry, rpx, rpy, rmx, rmy;

    st_init_tables();
    init_sc();
    st_foe_soa_reset(&soa);
    memset(hot, 0, sizeof(hot));
    memset(live, 0, sizeof(live));
    memset(&ship, 0, sizeof(ship));
    ship.x = 0; ship.y = 20000; ship.lives = 9; ship.invCnt = 0x3fffffff;

    for (i = 0; i < 8; i++) {
        hot[i].spc = 2;
        hot[i].x = (i - 4) * 3000;
        hot[i].y = -10000 + i * 2000;
        hot[i].px = hot[i].x; hot[i].py = hot[i].y;
        hot[i].d = (i * 97) & 1023;
        hot[i].spd = 40 + i * 3;
        hot[i].xRev = (i & 1) ? -1 : 1;
        hot[i].speedRank = (i == 3) ? (FIX_ONE / 2) : FIX_ONE;
        hot[i].vx = (i == 5) ? 3 : 0;
        hot[i].vy = (i == 6) ? -2 : 0;
        hot[i].bshape = i % 3;
        hot[i].color = i & 3;
        hot[i].bsize_f = 0.36f;
        live[i] = 1;
    }
    check(st_foe_import_live(&soa, hot, live, 8) == 8, "import_live 8");

    for (i = 0; i < 8; i++) {
        int slot = soa.live_idx[i];
        st_foe_export(&soa, slot, &hot[slot]);
        rx = hot[slot].x; ry = hot[slot].y;
        ref_move(&rx, &ry, &rpx, &rpy, &rmx, &rmy,
                 hot[slot].d, hot[slot].spd, hot[slot].vx, hot[slot].vy,
                 hot[slot].xRev, hot[slot].speedRank);
    }

    st_motion_step(&soa, &ship, 0, 180, 0, &ms);
    st_foe_export_live(&soa, hot, 8);

    {
        int ok = 1;
        for (i = 0; i < 8; i++) {
            int mx0 = (scget(hot[i].d) * hot[i].spd) >> 8;
            int my0 = -((scget(hot[i].d + 256) * hot[i].spd) >> 8);
            int emx, emy;
            if (hot[i].speedRank == FIX_ONE) { emx = mx0 + hot[i].vx; emy = my0 + hot[i].vy; }
            else if (hot[i].speedRank == 0)  { emx = 0; emy = 0; }
            else {
                emx = (int)(((fix_t)(mx0 + hot[i].vx) * hot[i].speedRank) / FIX_ONE);
                emy = (int)(((fix_t)(my0 + hot[i].vy) * hot[i].speedRank) / FIX_ONE);
            }
            emx *= hot[i].xRev;
            if (hot[i].mx != emx || hot[i].my != emy) {
                printf("  slot %d mx %d exp %d my %d exp %d\n",
                       i, hot[i].mx, emx, hot[i].my, emy);
                ok = 0;
            }
            if (hot[i].x != hot[i].px + hot[i].mx || hot[i].y != hot[i].py + hot[i].my) {
                printf("  slot %d pos integ\n", i);
                ok = 0;
            }
        }
        check(ok, "motion formula matches foe_sim");
    }

    st_drawlist_build(&soa, &dl, nominal);
    check(dl.n > 0, "drawlist nonempty");
    {
        int ok = 1;
        for (i = 0; i < dl.n; i++) {
            int slot = soa.live_idx[i];
            if (dl.items[i].x != soa.x[slot] || dl.items[i].y != soa.y[slot]) ok = 0;
            if (dl.items[i].size_f != soa.size_f[slot]) ok = 0;
        }
        check(ok, "drawitem world/size mirror soa");
    }

    /* 提交路径只调用 d2_shape 同表达式（此处无 d2 时仅链接检查） */
    printf("draw_submit items=%d (d2_shape args: x/10000, -y/10000, bsize_f, ang)\n", dl.n);

    if (errors == 0) printf("PASS: foe hot loop parity\n");
    else printf("FAIL: %d mismatches\n", errors);
    return errors ? 1 : 0;
}
