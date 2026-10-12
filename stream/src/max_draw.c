#include "maxarch.h"
#include <math.h>

#define MAX_DIV 1024

static int16_t s_tan[1026];
static int s_tan_ready;
static int16_t s_slow_dummy; /* silence unused if needed */

static void init_tan(void)
{
    int i, d = 0;
    double od = 6.28 / MAX_DIV;
    if (s_tan_ready) return;
    for (i = 0; i < 1024; i++) {
        while ((int)(sin(d * od) / cos(d * od) * 1024.0) < i) d++;
        s_tan[i] = (int16_t)d;
    }
    s_tan[1024] = s_tan[1025] = 128;
    s_tan_ready = 1;
}

int max_deg(int x, int y)
{
    int tx, ty, f, od, tn;
    init_tan();
    if (x == 0 && y == 0) return 512;
    if (x < 0) {
        tx = -x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = 1;  od = MAX_DIV * 3 / 4; tn = ty * 1024 / tx; }
            else         { f = -1; od = MAX_DIV;        tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = -1; od = MAX_DIV * 3 / 4; tn = ty * 1024 / tx; }
            else         { f = 1;  od = MAX_DIV / 2;     tn = tx * 1024 / ty; }
        }
    } else {
        tx = x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = -1; od = MAX_DIV / 4; tn = ty * 1024 / tx; }
            else         { f = 1;  od = 0;          tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = 1;  od = MAX_DIV / 4; tn = ty * 1024 / tx; }
            else         { f = -1; od = MAX_DIV / 2; tn = tx * 1024 / ty; }
        }
    }
    {
        int t = tn;
        if (t < 0) t = 0;
        if (t > 1025) t = 1025;
        return (od + s_tan[t] * f) & (MAX_DIV - 1);
    }
}

void max_draw_build(const MaxWorld* w, MaxDrawList* out)
{
    int16_t i;
    out->n = 0;
    for (i = 0; i < w->n_live; i++) {
        int slot = w->live_idx[i];
        const MaxBody* b = &w->body[slot];
        MaxDraw* d;
        if (!b->live || b->kind == 0) continue;
        if (out->n >= MAX_BODY) break;
        d = &out->items[out->n++];
        d->x = b->x; d->y = b->y;
        d->ang = (int16_t)(1023 - max_deg(b->x - b->px, b->y - b->py));
        d->size_f = b->size_f;
        d->shape = b->shape; d->color = b->color;
        d->cnt = 0;
    }
}

void max_draw_submit_batched(const MaxDrawList* dl, MaxSubmitFn fn, void* user)
{
    int32_t i = 0, n = dl->n;
    (void)s_slow_dummy;
    while (i < n) {
        int32_t j = i + 1;
        uint8_t sh = dl->items[i].shape, co = dl->items[i].color;
        /* 同 shape/color 连续段：调用方可用段首矩阵（角度仍逐颗，因 ang 常不同）。
         * 批的价值在少走调用/查表；矩阵缓存由 max_hal/emit 侧 StEmitCache 承担。 */
        while (j < n && dl->items[j].shape == sh && dl->items[j].color == co) j++;
        for (; i < j; i++) fn(&dl->items[i], user);
    }
}
