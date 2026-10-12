#include "bullet_soa.h"
#include <string.h>

void st_soa_init(BulletSoa* s)
{
    int16_t i;
    memset(s, 0, sizeof(*s));
    s->n_live = 0;
    s->n_free = ST_MAX_BODY;
    for (i = 0; i < ST_MAX_BODY; i++) {
        s->free_st[i] = (int16_t)(ST_MAX_BODY - 1 - i);
        s->live[i] = 0;
        s->xRev[i] = 1;
        s->speedRank[i] = FIX_ONE;
    }
    s->seq = 0;
}

int st_soa_spawn(BulletSoa* s)
{
    int slot;
    int16_t k;
    if (s->n_free <= 0) return -1;
    k = (int16_t)(s->n_free - 1);
    slot = s->free_st[k];
    s->n_free = k;
    s->live[slot] = 1;
    s->live_idx[s->n_live++] = (int16_t)slot;
    s->seq++;
    return slot;
}

void st_soa_kill(BulletSoa* s, int slot)
{
    int16_t i, n;
    if (slot < 0 || slot >= ST_MAX_BODY || !s->live[slot]) return;
    s->live[slot] = 0;
    n = s->n_live;
    for (i = 0; i < n; i++) {
        if (s->live_idx[i] == (int16_t)slot) {
            s->live_idx[i] = s->live_idx[n - 1];
            s->n_live = (int16_t)(n - 1);
            break;
        }
    }
    s->free_st[s->n_free++] = (int16_t)slot;
}

int st_soa_alive(const BulletSoa* s, int slot)
{
    return slot >= 0 && slot < ST_MAX_BODY && s->live[slot];
}

void st_soa_spawn_from(BulletSoa* s, const SpawnReq* r)
{
    int i = st_soa_spawn(s);
    if (i < 0) return;
    s->x[i] = s->px[i] = r->x;
    s->y[i] = s->py[i] = r->y;
    s->mx[i] = s->my[i] = 0;
    s->vx[i] = r->vx;
    s->vy[i] = r->vy;
    s->d[i] = r->d;
    s->spd[i] = r->spd;
    s->xRev[i] = r->xRev ? r->xRev : 1;
    s->speedRank[i] = r->speedRank ? r->speedRank : FIX_ONE;
    s->ang[i] = 512;
    s->cnt[i] = 0;
    s->cntTotal[i] = r->cntTotal;
    s->slowMvCnt[i] = 0;
    s->size_f[i] = r->size_f;
    s->shape[i] = r->shape;
    s->color[i] = (u8)(r->color % ST_COLORS);
    s->kind[i] = r->kind;
}
