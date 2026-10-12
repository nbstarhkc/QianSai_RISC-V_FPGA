#include "entity_soa.h"
#include <string.h>

void st_frag_soa_init(FragSoa* f)
{
    int i;
    memset(f, 0, sizeof(*f));
    for (i = 0; i < 512; i++) f->live[i] = 0;
    f->n_live = 0;
}

int st_frag_soa_add(FragSoa* f)
{
    int i;
    for (i = 0; i < 512; i++) {
        if (f->live[i]) continue;
        f->live[i] = 1;
        f->live_idx[f->n_live++] = (int16_t)i;
        return i;
    }
    return -1;
}

void st_frag_soa_kill(FragSoa* f, int slot)
{
    int16_t i, n;
    if (slot < 0 || slot >= 512 || !f->live[slot]) return;
    f->live[slot] = 0;
    n = f->n_live;
    for (i = 0; i < n; i++) {
        if (f->live_idx[i] == (int16_t)slot) {
            f->live_idx[i] = f->live_idx[n - 1];
            f->n_live = (int16_t)(n - 1);
            break;
        }
    }
}

void st_shot_soa_init(ShotSoa* s)
{
    memset(s, 0, sizeof(*s));
}

int st_shot_soa_add(ShotSoa* s)
{
    int i;
    for (i = 0; i < 64; i++) {
        if (s->live[i]) continue;
        s->live[i] = 1;
        s->live_idx[s->n_live++] = (int16_t)i;
        return i;
    }
    return -1;
}

void st_shot_soa_kill(ShotSoa* s, int slot)
{
    int16_t i, n;
    if (slot < 0 || slot >= 64 || !s->live[slot]) return;
    s->live[slot] = 0;
    n = s->n_live;
    for (i = 0; i < n; i++) {
        if (s->live_idx[i] == (int16_t)slot) {
            s->live_idx[i] = s->live_idx[n - 1];
            s->n_live = (int16_t)(n - 1);
            break;
        }
    }
}
