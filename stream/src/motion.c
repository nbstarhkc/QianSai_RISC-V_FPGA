/* motion.c — 逻辑步：sctbl 积分 + 慢速消失 + 出界 + 碰撞
 *
 * 积分公式对齐 foe_sim.c：
 *   mx0 = (sctbl[d]*spd)>>8; my0 = -((sctbl[d+256]*spd)>>8)
 *   mv = (mx0+vx, my0+vy) * speedRank   （speedRank==FIX_ONE 走快路）
 *   x += mx * xRev; y += my
 */
#include "motion.h"
#include "drawlist.h"
#include <string.h>
#include <math.h>

void st_init_tables(void);

/* 与 foe_init_tables 同式：sctbl[i] = (int)(sin(i*2pi/1024)*256)，含越界区 */
static int16_t s_sctbl[512 + 1536 + 256 + 32];
static int s_tbl_ready;

void st_init_tables(void)
{
    int i, lo = -512, hi = 1536 + 256 + 16;
    if (s_tbl_ready) return;
    for (i = lo; i < hi; i++) {
        /* 与原版相同公式（double）；热循环只查表 */
        double a = (double)i * (6.28 / ST_DIV);
        s_sctbl[i + 512] = (int16_t)(int)(sin(a) * 256.0);
    }
    s_tbl_ready = 1;
}

static inline int scget(int i)
{
    int idx = i + 512;
    if (idx < 0) idx = 0;
    if (idx >= (int)(sizeof(s_sctbl) / sizeof(s_sctbl[0]))) {
        idx = (int)(sizeof(s_sctbl) / sizeof(s_sctbl[0])) - 1;
    }
    return s_sctbl[idx];
}

int st_motion_step(BulletSoa* s, StShip* ship, int nowait, int process_slow_num,
                   int mode_ika_gw, StMotionStat* out)
{
    int n, i, nf = 0;
    StMotionStat st;
    memset(&st, 0, sizeof(st));
    st_init_tables();

    n = s->n_live;
    for (i = n - 1; i >= 0; i--) {
        int slot = s->live_idx[i];
        int mx0, my0, mx, my, amx, amy;
        fix_t rank;

        st.n_moved++;
        s->cnt[slot]++;
        s->cntTotal[slot]++;
        s->px[slot] = s->x[slot];
        s->py[slot] = s->y[slot];

        mx0 = (scget(s->d[slot]) * s->spd[slot]) >> 8;
        my0 = -((scget(s->d[slot] + 256) * s->spd[slot]) >> 8);
        rank = s->speedRank[slot];
        if (rank == FIX_ONE) {
            mx = mx0 + s->vx[slot];
            my = my0 + s->vy[slot];
        } else if (rank == 0) {
            mx = my = 0;
        } else {
            fix_t mxq = (fix_t)(mx0 + s->vx[slot]) * rank;
            fix_t myq = (fix_t)(my0 + s->vy[slot]) * rank;
            mx = (int)(mxq / FIX_ONE);
            my = (int)(myq / FIX_ONE);
        }
        s->mx[slot] = mx * s->xRev[slot];
        s->my[slot] = my;
        s->x[slot] += s->mx[slot];
        s->y[slot] += s->my[slot];
        st_update_ang(s, slot);

        if (s->kind[slot] != 0) {
            amx = s->mx[slot] < 0 ? -s->mx[slot] : s->mx[slot];
            amy = s->my[slot] < 0 ? -s->my[slot] : s->my[slot];
            if (amx + amy < 64) {
                if (++s->slowMvCnt[slot] > 60) {
                    st_soa_kill(s, slot);
                    st.n_killed++;
                    st.n_slow++;
                    continue;
                }
            } else {
                s->slowMvCnt[slot] = 0;
            }
        }

        if (s->kind[slot] == 0) { nf++; continue; }

        if (st_ship_hit(s, slot, ship)) {
            st_soa_kill(s, slot);
            st.n_killed++;
            st.n_hit++;
            if (ship->invCnt > 0) {
                /* eat only */
            } else {
                ship->shipUsed++;
                ship->lives--;
                if (ship->lives < 0) ship->gameOver = 1;
                else ship->invCnt = 240;
            }
            continue;
        }
        if (s->px[slot] < -ST_FIELD_W_8 / 2 || s->px[slot] >= ST_FIELD_W_8 / 2 ||
            s->py[slot] < -ST_FIELD_H_8 / 2 || s->py[slot] >= ST_FIELD_H_8 / 2) {
            st_soa_kill(s, slot);
            st.n_killed++;
            st.n_oob++;
            continue;
        }
        nf++;
    }

    /* interval 语义：返回给调用方的存活数用于降速 */
    st.n_live = nf;
    if (out) *out = st;
    (void)nowait;
    (void)process_slow_num;
    (void)mode_ika_gw;
    return nf;
}
