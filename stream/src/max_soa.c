#include "maxarch.h"
#include <string.h>

void max_world_init(MaxWorld* w)
{
    int i;
    memset(w, 0, sizeof(*w));
    w->n_free = MAX_BODY;
    for (i = 0; i < MAX_BODY; i++) {
        w->free_st[i] = MAX_BODY - 1 - i;
        w->body[i].live = 0;
        w->body[i].xRev = 1;
        w->body[i].speedRank = FIX_ONE;
    }
    w->ship_inv = 0x3fffffff;
    w->ship_lives = 9;
}

int max_spawn(MaxWorld* w, const MaxSpawn* s)
{
    int slot;
    MaxBody* b;
    if (w->n_free <= 0) return -1;
    slot = w->free_st[--w->n_free];
    b = &w->body[slot];
    b->x = b->px = s->x;
    b->y = b->py = s->y;
    b->mx = b->my = 0;
    b->vx = s->vx; b->vy = s->vy;
    b->d = s->d; b->spd = s->spd;
    b->xRev = s->xRev ? s->xRev : 1;
    b->speedRank = s->speedRank; /* 0 合法：speedRank==0 → 不动 */
    b->size_f = s->size_f;
    b->slow_cnt = 0;
    b->shape = s->shape; b->color = s->color; b->kind = s->kind;
    b->live = 1;
    w->live_idx[w->n_live++] = (int16_t)slot;
    return slot;
}

void max_kill(MaxWorld* w, int slot)
{
    int16_t i, n;
    MaxBody* b;
    if (slot < 0 || slot >= MAX_BODY) return;
    b = &w->body[slot];
    if (!b->live) return;
    b->live = 0;
    n = w->n_live;
    for (i = 0; i < n; i++) {
        if (w->live_idx[i] == (int16_t)slot) {
            w->live_idx[i] = w->live_idx[n - 1];
            w->n_live = (int16_t)(n - 1);
            break;
        }
    }
    w->free_st[w->n_free++] = slot;
}
