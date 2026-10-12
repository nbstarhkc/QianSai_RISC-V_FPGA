#include "foe_soa.h"
#include "drawlist.h"
#include <string.h>

void st_foe_soa_reset(BulletSoa* s) { st_soa_init(s); }

void st_foe_import(BulletSoa* s, int slot, const FoeHot* h)
{
    int i;
    if (slot < 0 || slot >= ST_MAX_BODY || !h) return;
    if (!s->live[slot]) {
        /* 已在 dense 里则复用；否则占用 free 槽但保持 slot 编号对齐 */
        int k;
        for (k = 0; k < s->n_free; k++) if (s->free_st[k] == (int16_t)slot) break;
        if (k < s->n_free) {
            s->free_st[k] = s->free_st[s->n_free - 1];
            s->n_free--;
        }
        s->live[slot] = 1;
        s->live_idx[s->n_live++] = (int16_t)slot;
    }
    i = slot;
    s->x[i] = h->x; s->y[i] = h->y;
    s->px[i] = h->px; s->py[i] = h->py;
    s->vx[i] = h->vx; s->vy[i] = h->vy;
    s->mx[i] = h->mx; s->my[i] = h->my;
    s->d[i] = h->d; s->spd[i] = h->spd;
    s->xRev[i] = h->xRev ? h->xRev : 1;
    s->cnt[i] = h->cnt; s->cntTotal[i] = h->cntTotal;
    s->slowMvCnt[i] = h->slowMvCnt;
    s->speedRank[i] = h->speedRank ? h->speedRank : FIX_ONE;
    s->shape[i] = (u8)h->bshape;
    s->color[i] = (u8)(h->color % ST_COLORS);
    s->size_f[i] = h->bsize_f;
    s->kind[i] = (h->spc == 0) ? 0 : ((h->spc == 1) ? 1 : 2);
    s->ang[i] = 1023 - st_get_deg(h->x - h->px, h->y - h->py);
}

void st_foe_export(const BulletSoa* s, int slot, FoeHot* h)
{
    if (!s || !h || slot < 0 || slot >= ST_MAX_BODY) return;
    h->x = s->x[slot]; h->y = s->y[slot];
    h->px = s->px[slot]; h->py = s->py[slot];
    h->vx = s->vx[slot]; h->vy = s->vy[slot];
    h->mx = s->mx[slot]; h->my = s->my[slot];
    h->d = s->d[slot]; h->spd = s->spd[slot];
    h->xRev = s->xRev[slot];
    h->cnt = s->cnt[slot]; h->cntTotal = s->cntTotal[slot];
    h->slowMvCnt = s->slowMvCnt[slot];
    h->speedRank = s->speedRank[slot];
    h->bshape = s->shape[slot];
    h->color = s->color[slot];
    h->bsize_f = s->size_f[slot];
}

int st_foe_import_live(BulletSoa* s, const FoeHot* pool, const uint8_t* live_flag, int n)
{
    int i, c = 0;
    if (!s || !pool || !live_flag) return 0;
    st_soa_init(s);
    for (i = 0; i < n && i < ST_MAX_BODY; i++) {
        if (!live_flag[i]) continue;
        if (pool[i].spc == 0) continue; /* BATTERY 不进弹体 dense 表 */
        st_foe_import(s, i, &pool[i]);
        c++;
    }
    return c;
}

void st_foe_export_live(const BulletSoa* s, FoeHot* pool, int n)
{
    int i;
    if (!s || !pool) return;
    for (i = 0; i < s->n_live && i < ST_MAX_BODY; i++) {
        int slot = s->live_idx[i];
        if (slot >= 0 && slot < n) st_foe_export(s, slot, &pool[slot]);
    }
}
