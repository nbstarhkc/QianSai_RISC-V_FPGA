#include "emit.h"
#include <string.h>
#include <math.h>

void st_emit_init(EmitSys* e)
{
    memset(e, 0, sizeof(*e));
    e->s_rand = 1u;
}

void st_rand_seed(EmitSys* e, uint32_t seed)
{
    e->s_rand = seed ? seed : 1u;
}

int st_rand(EmitSys* e)
{
    /* MSVC CRT：与 foe_sim rand_msvc 同式 */
    e->s_rand = e->s_rand * 214013u + 2531011u;
    return (int)((e->s_rand >> 16) & 0x7fff);
}

int st_emit_add(EmitSys* e, const Emitter* proto)
{
    int i;
    for (i = 0; i < ST_EMIT_LIVE_MAX; i++) {
        if (e->em[i].live) continue;
        e->em[i] = *proto;
        e->em[i].live = 1;
        e->n_em++;
        return i;
    }
    return -1;
}

/* 逻辑角 → 与旧 foe 单位一致的 d（0..1023），再靠 sctbl 走 */
static void spawn_one(BulletSoa* s, const Emitter* em, int way, int nways)
{
    SpawnReq r;
    int d;
    memset(&r, 0, sizeof(r));
    /* 均分圆周 ways 发（占位；后续接真实 barrage IR） */
    d = (em->base_aim + way * (ST_DIV / (nways > 0 ? nways : 1))) & (ST_DIV - 1);
    r.x = em->x;
    r.y = em->y;
    r.d = d;
    r.spd = em->fire_period ? 100 : 80;
    r.xRev = em->xRev ? em->xRev : 1;
    r.speedRank = em->speedRank ? em->speedRank : FIX_ONE;
    r.vx = r.vy = 0;
    r.shape = em->shape;
    r.color = em->color;
    r.kind = 2;
    r.size_f = em->size_f > 0 ? em->size_f : 0.36f;
    st_soa_spawn_from(s, &r);
}

int st_emit_step(EmitSys* e, BulletSoa* s, int turn)
{
    int i, nways, w, spawned = 0;
    for (i = 0; i < ST_EMIT_LIVE_MAX; i++) {
        Emitter* em = &e->em[i];
        if (!em->live) continue;
        if (em->slot >= 0 && !st_soa_alive(s, em->slot)) {
            em->live = 0;
            e->n_em--;
            continue;
        }
        if (em->slot >= 0) {
            em->x = s->x[em->slot];
            em->y = s->y[em->slot];
        }
        if (turn < em->next_fire) continue;
        nways = em->fire_ways > 0 ? em->fire_ways : 1;
        if (nways > 64) nways = 64;
        for (w = 0; w < nways; w++) {
            spawn_one(s, em, w, nways);
            spawned++;
        }
        em->next_fire = turn + (em->fire_period > 0 ? em->fire_period : 16);
    }
    return spawned;
}
