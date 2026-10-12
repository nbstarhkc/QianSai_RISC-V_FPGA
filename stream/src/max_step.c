/* max_step.c — 与旧 foe 运动同式整数积分；dense 顺序流 */
#include "maxarch.h"
#include <math.h>
#include <string.h>

#define MAX_DIV 1024
#define MAX_FSR 10000
#define MAX_W8  (320 << 8)
#define MAX_H8  (480 << 8)
#define SLOW_MOVE 64
#define SLOW_VANISH 60
#define HIT_W2 90000
#define AABB 8000

static int16_t s_sc[512 + 1536 + 256 + 32];
static int s_sc_ready;

static void init_sc(void)
{
    int i, lo = -512, hi = 1536 + 256 + 16;
    if (s_sc_ready) return;
    for (i = lo; i < hi; i++) {
        double a = (double)i * (6.28 / MAX_DIV);
        s_sc[i + 512] = (int16_t)(int)(sin(a) * 256.0);
    }
    s_sc_ready = 1;
}

static inline int scget(int i)
{
    int idx = i + 512;
    if (idx < 0) idx = 0;
    if (idx >= (int)(sizeof(s_sc) / sizeof(s_sc[0])))
        idx = (int)(sizeof(s_sc) / sizeof(s_sc[0])) - 1;
    return s_sc[idx];
}

static int ship_sweep(const MaxBody* b, const MaxWorld* w)
{
    int64_t adx = (int64_t)b->x - w->ship_x;
    int64_t ady = (int64_t)b->y - w->ship_y;
    int64_t bmx, bmy, sx, sy, length, projection, distance;
    if (adx < 0) adx = -adx;
    if (ady < 0) ady = -ady;
    if (adx > AABB || ady > AABB) return 0;
    bmx = (b->x - b->px) >> 2;
    bmy = (b->y - b->py) >> 2;
    sx  = (w->ship_x - b->px) >> 2;
    sy  = (w->ship_y - b->py) >> 2;
    length = bmx * bmx + bmy * bmy;
    projection = bmx * sx + bmy * sy;
    distance = sx * sx + sy * sy;
    if (projection >= length) {
        sx -= bmx; sy -= bmy;
        distance = sx * sx + sy * sy;
    } else if (projection > 0) {
        distance -= projection * projection / length;
    }
    return distance < HIT_W2;
}

int max_step(MaxWorld* w)
{
    int16_t li;
    init_sc();
    w->n_step++;
    for (li = w->n_live - 1; li >= 0; li--) {
        int slot = w->live_idx[li];
        MaxBody* b = &w->body[slot];
        int mx0, my0, mx, my, amx, amy;
        fix_t rank;
        if (!b->live) continue;

        b->px = b->x; b->py = b->y;
        mx0 = (scget(b->d) * b->spd) >> 8;
        my0 = -((scget(b->d + 256) * b->spd) >> 8);
        rank = b->speedRank;
        if (rank == FIX_ONE) {
            mx = mx0 + b->vx;
            my = my0 + b->vy;
        } else if (rank == 0) {
            mx = my = 0;
        } else {
            mx = (int)(((fix_t)(mx0 + b->vx) * rank) / FIX_ONE);
            my = (int)(((fix_t)(my0 + b->vy) * rank) / FIX_ONE);
        }
        b->mx = mx * b->xRev;
        b->my = my;
        b->x += b->mx;
        b->y += b->my;

        if (b->kind != 0) {
            amx = b->mx < 0 ? -b->mx : b->mx;
            amy = b->my < 0 ? -b->my : b->my;
            if (amx + amy < SLOW_MOVE) {
                if (++b->slow_cnt > SLOW_VANISH) {
                    b->slow_cnt = 0;
                    w->n_slow++;
                    max_kill(w, slot);
                    continue;
                }
            } else {
                b->slow_cnt = 0;
            }
        }

        if (b->kind == 0) continue;

        if (ship_sweep(b, w)) {
            w->n_hit++;
            max_kill(w, slot);
            if (w->ship_inv > 0) {
                /* eat only */
            } else {
                w->ship_lives--;
                if (w->ship_lives < 0) w->ship_inv = 0;
                else w->ship_inv = 240;
            }
            continue;
        }
        if (b->px < -MAX_W8 / 2 || b->px >= MAX_W8 / 2 ||
            b->py < -MAX_H8 / 2 || b->py >= MAX_H8 / 2) {
            w->n_oob++;
            max_kill(w, slot);
            continue;
        }
    }
    return w->n_live;
}
