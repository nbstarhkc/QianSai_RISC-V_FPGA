#include "maxarch.h"
#include <string.h>

#define MAX_DIV_LOCAL 1024

void max_emit_init(MaxEmitter* e) { memset(e, 0, sizeof(*e)); }

int max_emit_step(MaxEmitter* em, int n_em, MaxWorld* w, int turn)
{
    int i, spawned = 0;
    for (i = 0; i < n_em; i++) {
        MaxEmitter* e = &em[i];
        int ways, k;
        if (!e->live) continue;
        if (turn < e->next_turn) continue;
        e->next_turn = turn + (e->period > 0 ? e->period : 16);
        ways = e->ways > 0 ? e->ways : 1;
        for (k = 0; k < ways; k++) {
            MaxSpawn s;
            memset(&s, 0, sizeof(s));
            s.x = e->x; s.y = e->y;
            s.d = (e->aim + k * (MAX_DIV_LOCAL / ways)) & 1023;
            s.spd = 80;
            s.xRev = e->xRev ? e->xRev : 1;
            s.speedRank = e->speedRank;
            s.shape = e->shape; s.color = e->color; s.kind = 2;
            s.size_f = e->size_f > 0 ? e->size_f : 0.36f;
            if (max_spawn(w, &s) >= 0) spawned++;
        }
    }
    return spawned;
}
