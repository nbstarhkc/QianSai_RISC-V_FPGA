#include "rr_rt.h"
#include "draw_submit.h"
#include <string.h>
#include <math.h>

/* ================= dense live ================= */
void st_live_init(StLive* L) { memset(L, 0, sizeof(*L)); }

void st_live_add(StLive* L, int slot)
{
    if (slot < 0 || slot >= ST_MAX_BODY || L->in[slot]) return;
    L->in[slot] = 1;
    L->idx[L->n++] = (int16_t)slot;
}

void st_live_del(StLive* L, int slot)
{
    int16_t i, n;
    if (slot < 0 || slot >= ST_MAX_BODY || !L->in[slot]) return;
    L->in[slot] = 0;
    n = L->n;
    for (i = 0; i < n; i++) {
        if (L->idx[i] == (int16_t)slot) {
            L->idx[i] = L->idx[n - 1];
            L->n = (int16_t)(n - 1);
            break;
        }
    }
}

/* ================= Cmd 池 ================= */
void st_cmd_pool_init(StCmdPool* p)
{
    int i;
    memset(p, 0, sizeof(*p));
    p->n_free = ST_MAX_BODY;
    for (i = 0; i < ST_MAX_BODY; i++) p->free_st[i] = (int16_t)(ST_MAX_BODY - 1 - i);
}

int st_cmd_alloc(StCmdPool* p)
{
    int slot;
    if (p->n_free <= 0) return -1;
    slot = p->free_st[--p->n_free];
    p->slots[slot].used = 1;
    p->slots[slot].n_impl = 0;
    p->slots[slot].n_live_impl = 0;
    p->n_used++;
    return slot;
}

void st_cmd_free(StCmdPool* p, int slot)
{
    if (slot < 0 || slot >= ST_MAX_BODY || !p->slots[slot].used) return;
    p->slots[slot].used = 0;
    p->slots[slot].n_live_impl = 0;
    p->free_st[p->n_free++] = (int16_t)slot;
    p->n_used--;
}

int st_cmd_all_end(const StCmdPool* p, int slot)
{
    if (slot < 0 || slot >= ST_MAX_BODY) return 1;
    return p->slots[slot].used && p->slots[slot].n_live_impl == 0;
}

void st_cmd_note_impl_end(StCmdPool* p, int slot)
{
    if (slot < 0 || slot >= ST_MAX_BODY) return;
    if (p->slots[slot].n_live_impl > 0) p->slots[slot].n_live_impl--;
}

/* ================= draw ================= */
void st_draw_build(const BulletSoa* s, DrawList* out, float nominal[3])
{
    st_drawlist_build((BulletSoa*)s, out, nominal);
}

void st_draw_submit(const DrawList* out)
{
    (void)out;
    /* 提交见 draw_submit.c 的 st_drawlist_submit_d2（需链接 d2_shape）。 */
}

/* ================= emit cache ================= */
/* 与 draw2_sim emit_cell_ang 同表：ang 1024 档，scale→s16.16 */
static int32_t st_cosi(int ang);
static int32_t st_sini(int ang);

void st_emit_cache_init(StEmitCache* c)
{
    memset(c, 0, sizeof(*c));
    c->last_ang = -1;
}

int st_ang_axis_aligned(int ang)
{
    ang &= 1023;
    return ang == 0 || ang == 256 || ang == 512 || ang == 768;
}

static int32_t mul16(int32_t x, int32_t y)
{
    return (int32_t)(((int64_t)x * (int64_t)y) >> 16);
}

int st_emit_cache_mat(StEmitCache* c, int ang, float scale,
                      int32_t* a, int32_t* b, int32_t* cc, int32_t* d,
                      int32_t* ia, int32_t* ib, int32_t* ic, int32_t* id,
                      int32_t* sc_fix, int32_t* inv_fix)
{
    int32_t cs, sn;
    ang &= 1023;
    *sc_fix = (int32_t)(scale * 65536.0f);
    if (c->last_ang == ang && c->last_sc_fix == *sc_fix) {
        c->hits++;
        *a = c->last_a; *b = c->last_b; *cc = c->last_cc; *d = c->last_d;
        *ia = c->last_ia; *ib = c->last_ib; *ic = c->last_ic; *id = c->last_id;
        *inv_fix = c->last_inv_fix;
        return 1;
    }
    c->misses++;
    *inv_fix = (int32_t)(65536.0f / scale);
    cs = st_cosi(ang); sn = st_sini(ang);
    *a  =  mul16(cs, *sc_fix); *b  = -mul16(sn, *sc_fix);
    *cc =  mul16(sn, *sc_fix); *d  =  mul16(cs, *sc_fix);
    *ia =  mul16(cs, *inv_fix); *ib = mul16(sn, *inv_fix);
    *ic = -*ib;                 *id = *ia;
    c->last_ang = ang; c->last_sc_fix = *sc_fix; c->last_inv_fix = *inv_fix;
    c->last_a = *a; c->last_b = *b; c->last_cc = *cc; c->last_d = *d;
    c->last_ia = *ia; c->last_ib = *ib; c->last_ic = *ic; c->last_id = *id;
    return 0;
}

/* d2_cosi/d2_sini 同式：1024 档查表（启动填一次） */
static int32_t s_cs[1024], s_sn[1024];
static int s_trig_ready;
static void st_init_trig(void)
{
    int i;
    if (s_trig_ready) return;
    for (i = 0; i < 1024; i++) {
        double a = (double)i * (3.14159265358979323846 * 2.0 / 1024.0);
        s_cs[i] = (int32_t)(cos(a) * 65536.0);
        s_sn[i] = (int32_t)(sin(a) * 65536.0);
    }
    s_trig_ready = 1;
}
static int32_t st_cosi(int ang) { st_init_trig(); return s_cs[ang & 1023]; }
static int32_t st_sini(int ang) { st_init_trig(); return s_sn[ang & 1023]; }

/* ================= collide ================= */
int st_ship_hit_aabb(const BulletSoa* s, int i, const StShip* ship)
{
    int64_t adx = (int64_t)s->x[i] - ship->x;
    int64_t ady = (int64_t)s->y[i] - ship->y;
    if (adx < 0) adx = -adx;
    if (ady < 0) ady = -ady;
    return !(adx > 8000 || ady > 8000);
}

int st_ship_hit_ordered(const BulletSoa* s, int i, const StShip* ship,
                        StIkaGwFn ika_gw, void* user)
{
    /* 旧：IKA/GW 先于 AABB（player_sim.c:170）。语义：吸收/反射可不碰自机盒。
     * 但 get_distance 粗界远大于 8000 时结果等价于先 AABB 再 IKA——
     * 此处保持原顺序，仅在 AABB 阶段避免扫掠。调用方可先 st_ship_hit_aabb。 */
    if (ika_gw && ika_gw(i, user)) return 1;
    return st_ship_hit(s, i, ship);
}

/* ================= entity helpers ================= */
void st_hitset_clear(StHitSet* s) { memset(s, 0, sizeof(*s)); }
void st_hitset_set(StHitSet* s, int i)
{
    if (i < 0 || i >= ST_HITSET_BITS) return;
    s->bits[i >> 5] |= 1u << (i & 31);
}
int st_hitset_test(const StHitSet* s, int i)
{
    if (i < 0 || i >= ST_HITSET_BITS) return 0;
    return (s->bits[i >> 5] >> (i & 31)) & 1u;
}
