#include "rr_wide.h"
#ifdef RR_BOARD
#include "rr_board.h"
#endif
/* foe_sim.c — foe 池/驱动（foe.cc + foecommand.cc + genmcr.h 的移植）。
 * 行为与 fix_driver.c 原先的内联版本一致（对拍不回归是硬要求）。
 */
#include "foe_sim.h"
#include "player_sim.h"   /* 瞄准要用 ship 的位置（原版 getPlayerDeg） */

extern int mode;   /* boss_sim.c（IKA 模式的弹色收敛 / 电池翻色） */
#ifndef IKA_MODE
#define NORMAL_MODE 0
#define PSY_MODE 1
#define IKA_MODE 2
#define GW_MODE 3
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---------------------------------------------------------------- MT19937 */
/* 来自 src/mt19937int.c（Nishimura & Matsumoto, BSD），类型改成 uint32_t
 * 以免依赖 unsigned long 的平台宽度（Windows 32 位 / Linux 64 位不同）。 */
#define MT_N 624
#define MT_M 397
#define MT_MATRIX_A 0x9908b0dfUL
#define MT_UPPER_MASK 0x80000000UL
#define MT_LOWER_MASK 0x7fffffffUL

static uint32_t mt[MT_N];
static int mti = MT_N + 1;

void foe_set_seed(unsigned long s)
{
    int i;
    mt[0] = (uint32_t)(s & 0xffffffffUL);
    for (i = 1; i < MT_N; i++) {
        mt[i] = (uint32_t)(1812433253UL * (mt[i - 1] ^ (mt[i - 1] >> 30)) + (uint32_t)i);
        mt[i] &= 0xffffffffUL;
    }
    mti = MT_N;
}

unsigned long nextRand(void)
{
    uint32_t y;
    static const uint32_t mag01[2] = { 0x0UL, MT_MATRIX_A };
    if (mti >= MT_N) {
        int kk;
        if (mti == MT_N + 1) foe_set_seed(5489UL);
        for (kk = 0; kk < MT_N - MT_M; kk++) {
            y = (mt[kk] & MT_UPPER_MASK) | (mt[kk + 1] & MT_LOWER_MASK);
            mt[kk] = mt[kk + MT_M] ^ (y >> 1) ^ mag01[y & 0x1UL];
        }
        for (; kk < MT_N - 1; kk++) {
            y = (mt[kk] & MT_UPPER_MASK) | (mt[kk + 1] & MT_LOWER_MASK);
            mt[kk] = mt[kk + (MT_M - MT_N)] ^ (y >> 1) ^ mag01[y & 0x1UL];
        }
        y = (mt[MT_N - 1] & MT_UPPER_MASK) | (mt[0] & MT_LOWER_MASK);
        mt[MT_N - 1] = mt[MT_M - 1] ^ (y >> 1) ^ mag01[y & 0x1UL];
        mti = 0;
    }
    y = mt[mti++];
    y ^= (y >> 11);
    y ^= (y << 7) & 0x9d2c5680UL;
    y ^= (y << 15) & 0xefc60000UL;
    y ^= (y >> 18);
    return (unsigned long)y;
}

/* ---------------------------------------------------------------- barrage 池 */
#ifdef RR_BOARD
/* 板端：blob 驻留在只读区（预烘进 app），parser 原地指过去，不需要 1.3 MB 的拷贝缓冲 */
static BmlParser g_parsers[MAX_BARRAGE];
static int g_barrage_count = 0;

int foe_load_barrage_mem(const uint8_t* data, int len)
{
    int idx;
    if (g_barrage_count >= MAX_BARRAGE || len <= 0) return -1;
    idx = g_barrage_count;
    if (bml_parse(&g_parsers[idx], data, len) != 0) return -1;
    g_barrage_count++;
    return idx;
}
#else
static uint8_t g_blob[MAX_BARRAGE][BARRAGE_BLOB_MAX];
static BmlParser g_parsers[MAX_BARRAGE];
static int g_barrage_count = 0;

int foe_load_barrage(const char* path)
{
    FILE* f = fopen(path, "rb");
    long n;
    int idx;
    if (!f) return -1;
    if (g_barrage_count >= MAX_BARRAGE) { fclose(f); return -1; }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > BARRAGE_BLOB_MAX) { fclose(f); return -1; }
    idx = g_barrage_count;
    if (fread(g_blob[idx], 1, (size_t)n, f) != (size_t)n) { fclose(f); return -1; }
    fclose(f);
    if (bml_parse(&g_parsers[idx], g_blob[idx], (int)n) != 0) return -1;
    g_barrage_count++;
    return idx;
}
#endif /* RR_BOARD */

const BmlParser* foe_barrage(int idx)
{
    if (idx < 0 || idx >= g_barrage_count) return NULL;
    return &g_parsers[idx];
}

int foe_barrage_count(void) { return g_barrage_count; }

/* ---------------------------------------------------------------- 定点辅助 */
fix_t foe_f_sqrt(fix_t x)
{
    /* 定点的 sqrt：sqrt(x/2^48)*2^48 = floor(isqrt(x * 2^48))。
     * PC：整数二分（精确，与验证过的一致）。
     * 板端：RV32 没有 rr_wide，用 double —— 这是距离/尺寸类量
     * （只喂 speedRank 的乘数），1e-16 的相对误差在像素上看不见。 */
    if (x <= 0) return 0;
#ifdef RR_BOARD
    return (fix_t)(sqrt((double)x / 281474976710656.0) * 281474976710656.0);
#else
    {
    rr_uwide v, lo, hi, mid;
    int i;
    v = (rr_uwide)x << FIX_SHIFT;
    lo = 0;
    hi = ((rr_uwide)1) << 57;
    for (i = 0; i < 128; i++) {
        mid = (lo + hi + 1) >> 1;
        if (mid * mid <= v) lo = mid;
        else hi = mid - 1;
        if (hi <= lo) break;
    }
    return (fix_t)lo;
    }
#endif
}

/* degutil.c 的 getDeg / getDistanceFloat（boss 与 frag 共用） */
int get_deg(int x, int y)
{
    int tx, ty;
    int f, od, tn;
    if (x == 0 && y == 0) return 512;
    if (x < 0) {
        tx = -x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = 1; od = DIV * 3 / 4; tn = ty * 1024 / tx; }
            else { f = -1; od = DIV; tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = -1; od = DIV * 3 / 4; tn = ty * 1024 / tx; }
            else { f = 1; od = DIV / 2; tn = tx * 1024 / ty; }
        }
    } else {
        tx = x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = -1; od = DIV / 4; tn = ty * 1024 / tx; }
            else { f = 1; od = 0; tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = 1; od = DIV / 4; tn = ty * 1024 / tx; }
            else { f = -1; od = DIV / 2; tn = tx * 1024 / ty; }
        }
    }
    return (od + tantbl_get(tn) * f) & (DIV - 1);
}

float get_distance_float(float x, float y)
{
    if (x < 0) x = -x;
    if (y < 0) y = -y;
    if (x > y) return x + (y / 2);
    return y + (x / 2);
}

/* ---------------------------------------------------------------- 单位换算 */
int foe_deg_to_unit(fix_t deg)
{
    rr_wide v = ((rr_wide)deg * DIV) / 360;
    return ((int)(v / FIX_ONE)) & (DIV - 1);
}

int foe_deg_to_unit_raw(fix_t deg)
{
    rr_wide v = ((rr_wide)deg * DIV) / 360;
    return (int)(v / FIX_ONE);
}

int foe_spd_to_int(fix_t spd)
{
    return (int)(((rr_wide)spd * COMMAND_SCREEN_SPD_RATE) / FIX_ONE);
}

fix_t foe_unit_to_deg(int d)
{
    return (fix_t)(((rr_wide)d * 360 * FIX_ONE) / DIV);
}

fix_t foe_spd_to_fix(int spd)
{
    return (fix_t)(((rr_wide)spd * FIX_ONE) / COMMAND_SCREEN_SPD_RATE);
}

/* ---------------------------------------------------------------- sctbl
 * 与原版 degutil.c 同一公式；范围扩到 d ∈ [-512, 1536+256] —— 原版
 * doChangeDirection 不掩码，d 可以越界，那时 sctbl[d+256] 是越界读（UB）。
 * 这里确定化为按公式填满整个使用范围（两版 driver 一致）。 */
#define SC_IDX_BASE 512
#define SC_IDX_N (SC_IDX_BASE + 1536 + 256 + 16)
static int sctbl_raw[SC_IDX_N];
static int* const sctbl = sctbl_raw + SC_IDX_BASE;

static void foe_init_tantbl(void);

void foe_init_tables(void)
{
    int i;
    for (i = -SC_IDX_BASE; i < SC_IDX_N - SC_IDX_BASE; i++)
        sctbl[i] = (int)(sin(i * (6.28 / DIV)) * 256);
    foe_init_tantbl();
}

static int sctbl_get(int i) { return sctbl[i]; }

/* degutil.c 的 tantbl（getDeg 用）。构造方式逐字照抄：
 *   d 递增到 (int)(tan(d*6.28/1024)*1024) >= i 为止 */
static int tantbl[1024 + 2];

static void foe_init_tantbl(void)
{
    int i, d = 0;
    double od = 6.28 / DIV;
    for (i = 0; i < 1024; i++) {
        while ((int)(sin(d * od) / cos(d * od) * 1024) < i) d++;
        tantbl[i] = d;
    }
    tantbl[1024] = tantbl[1025] = 128;
}

int sctbl_shared(int i) { return sctbl[i]; }
int tantbl_get(int i)
{
    if (i < 0) i = 0;
    if (i > 1025) i = 1025;
    return tantbl[i];
}

/* ---------------------------------------------------------------- foe 池 */
#ifdef RR_BOARD
/* 板端把三个大池放进 DDR 竞技场：单是 Cmd（4 份 BmlImpl）就 ~6.5 KB，
 * 1024 份就是 6.6 MB，放 .bss 会把 app 区撑爆。指针类型在 Cmd 定义之后补。 */
Foe* foes;
#else
Foe foes[FOE_MAX];
#endif
int nowait = 0;
int processSpeedDownBulletsNum = 180;
int interval = 16;
fix_t g_aim_fix = 90 * FIX_ONE;

static int foeIdx = FOE_MAX;
#define CMD_MAX_IMPL 4
typedef struct Cmd {
    BmlImpl impls[CMD_MAX_IMPL];
    int     count;
} Cmd;
#ifndef RR_BOARD
static BmlRunner g_runner[FOE_MAX];
static Cmd     g_cmd[FOE_MAX];
static uint8_t g_cmd_used[FOE_MAX];
#else
static BmlRunner* g_runner_p;
static Cmd*       g_cmd_p;
static uint8_t*   g_cmd_used_p;
#define g_runner    g_runner_p
#define g_cmd       g_cmd_p
#define g_cmd_used  g_cmd_used_p
void foe_pools_init(void)
{
    foes        = (Foe*)rr_arena_alloc(sizeof(Foe) * FOE_MAX, 8);
    g_runner_p  = (BmlRunner*)rr_arena_alloc(sizeof(BmlRunner) * FOE_MAX, 8);
    g_cmd_p     = (Cmd*)rr_arena_alloc(sizeof(Cmd) * FOE_MAX, 8);
    g_cmd_used_p= (uint8_t*)rr_arena_alloc((uint32_t)FOE_MAX, 8);
    if (!foes || !g_runner_p || !g_cmd_p || !g_cmd_used_p) rr_printf("[rr] DDR arena full!\n");
}
#endif
static int     g_last_tick = 0;

/* MSVC CRT rand 复刻（$rand 用；原版 getRand() 未覆写） */
static unsigned int g_rand_state = 1;
void foe_srand_msvc(unsigned int s) { g_rand_state = s; }
static int rand_msvc(void)
{
    g_rand_state = g_rand_state * 214013u + 2531011u;
    return (int)((g_rand_state >> 16) & 0x7fff);
}

int foe_index_of(const Foe* fe) { return (int)(fe - foes); }

/* Shadow of the spc field. A Foe record is ~224 B and the pool holds FOE_MAX
   (1024) of them in DDR, while the CPU D-cache is 4 KiB: probing every slot is
   one cache miss per slot, about a millisecond per scan, and the pool is
   scanned by the simulation, the renderer, the boss hit test and the telemetry
   counter every frame. This 1 KiB byte array is read sequentially (16 cache
   lines), so only the slots that really hold something touch the records.
   Every write to spc goes through foe_mark() to keep the two in step. */
uint8_t foe_live_flag[FOE_MAX];
static inline void foe_mark(Foe* fe, int v)
{
    fe->spc = v;
    foe_live_flag[foe_index_of(fe)] = (uint8_t)(v != NOT_EXIST);
}

void foe_init(void)
{
    int i;
    for (i = 0; i < FOE_MAX; i++) {
        foes[i].spc = NOT_EXIST; foe_live_flag[i] = 0; g_cmd_used[i] = 0;
    }
    foeIdx = FOE_MAX;
}

Foe* foe_get_next(void)
{
    int i;
    for (i = 0; i < FOE_MAX; i++) {
        foeIdx--; if (foeIdx < 0) foeIdx = FOE_MAX - 1;
        if (!foe_live_flag[foeIdx]) break;
    }
    if (i >= FOE_MAX) return NULL;
    return &foes[foeIdx];
}

void foe_remove_forced(Foe* fe)
{
    foe_mark(fe, NOT_EXIST);
    g_cmd_used[foe_index_of(fe)] = 0;
}

void foe_remove_command(Foe* fe)
{
    if (fe->spc == BATTERY) return;
    foe_mark(fe, NOT_EXIST_TMP);
}

/* foe.cc: removeFoe —— battery 受保护（越界检查走的是这条） */
void foe_remove(Foe* fe)
{
    if (fe->spc == BATTERY) return;
    foe_remove_forced(fe);
}

static int cmd_is_end(const Cmd* c)
{
    int k;
    for (k = 0; k < c->count; k++)
        if (bml_impl_is_end(&c->impls[k])) return 1;
    return 0;
}

/* BulletMLRunner(parser)：每个 top action 一个 impl */
static void cmd_init_top(Cmd* c, int foe_index, const BmlParser* p)
{
    int k;
    c->count = (int)p->hdr->topCount;
    if (c->count > CMD_MAX_IMPL) c->count = CMD_MAX_IMPL;
    for (k = 0; k < c->count; k++) {
        BmlState st;
        st.node_count = 1;
        st.nodes[0] = p->topActions[k];
        st.nparams = 0;
        bml_impl_init(&c->impls[k], p, &g_runner[foe_index], &st);
    }
}

/* ---------------------------------------------------------------- runner 回调 */
#define RUNNER_R(sel) ((Foe*)r->user)
/* 注意 sel 用不上，保留宏只是为了可读性 */
static fix_t cb_bullet_direction(BmlRunner* r) { return foe_unit_to_deg(((Foe*)r->user)->d); }
/* foe.cc: getPlayerDeg(x,y) = getDeg(ship.pos - (x,y)) —— 瞄准的是自机，
 * 不是固定方向。r->user 就是开火的那个 Foe（runner_setup 里绑的）。 */
int g_aim_use_player = 0;   /* 1 = 瞄准自机（游戏用）；0 = 用 g_aim_fix（对拍工具用） */
static fix_t cb_aim_direction(BmlRunner* r)
{
    if (!g_aim_use_player) return g_aim_fix;
    {
        Foe* fe = (Foe*)r->user;
        return foe_unit_to_deg(get_deg(ship.x - fe->x, ship.y - fe->y));
    }
}
static fix_t cb_bullet_speed(BmlRunner* r) { return foe_spd_to_fix(((Foe*)r->user)->spd); }
static fix_t cb_default_speed(BmlRunner* r) { (void)r; return FIX_ONE; }
static fix_t cb_rank(BmlRunner* r) { return ((Foe*)r->user)->rank; }
static fix_t cb_rand(BmlRunner* r)
{
    (void)r;
    return (fix_t)(((rr_wide)rand_msvc() * FIX_ONE) / RAND_MAX);
}
static int cb_turn(BmlRunner* r) { (void)r; return g_last_tick; }

static void add_foe_normal(Foe* parent, int d, int spd, int color);
static void add_foe_active(Foe* parent, int d, int spd, int color, const BmlState* st);

static void cb_create_simple(BmlRunner* r, fix_t direction, fix_t speed)
{
    Foe* fe = (Foe*)r->user;
    add_foe_normal(fe, foe_deg_to_unit(direction), foe_spd_to_int(speed), fe->color + 1);
    fe->fireCnt++;
}
static void cb_create_active(BmlRunner* r, const BmlState* st, fix_t direction, fix_t speed)
{
    Foe* fe = (Foe*)r->user;
    add_foe_active(fe, foe_deg_to_unit(direction), foe_spd_to_int(speed), fe->color + 1, st);
    fe->fireCnt++;
}
static void cb_vanish(BmlRunner* r) { foe_remove_command((Foe*)r->user); }
static void cb_change_direction(BmlRunner* r, fix_t d) { ((Foe*)r->user)->d = foe_deg_to_unit_raw(d); }
static void cb_change_speed(BmlRunner* r, fix_t s) { ((Foe*)r->user)->spd = foe_spd_to_int(s); }
static void cb_accel_x(BmlRunner* r, fix_t ax)
{
    ((Foe*)r->user)->vx = (int)(((rr_wide)ax * COMMAND_SCREEN_VEL_RATE) / FIX_ONE);
}
static void cb_accel_y(BmlRunner* r, fix_t ay)
{
    ((Foe*)r->user)->vy = (int)(((rr_wide)ay * COMMAND_SCREEN_VEL_RATE) / FIX_ONE);
}
static fix_t cb_speed_x(BmlRunner* r)
{
    return (fix_t)(((rr_wide)((Foe*)r->user)->vx * FIX_ONE) / COMMAND_SCREEN_VEL_RATE);
}
static fix_t cb_speed_y(BmlRunner* r)
{
    return (fix_t)(((rr_wide)((Foe*)r->user)->vy * FIX_ONE) / COMMAND_SCREEN_VEL_RATE);
}

static void runner_setup(int idx)
{
    BmlRunner* r = &g_runner[idx];
    memset(r, 0, sizeof(*r));
    r->user = &foes[idx];
    r->get_bullet_direction = cb_bullet_direction;
    r->get_aim_direction = cb_aim_direction;
    r->get_bullet_speed = cb_bullet_speed;
    r->get_default_speed = cb_default_speed;
    r->get_rank = cb_rank;
    r->get_rand = cb_rand;
    r->get_turn = cb_turn;
    r->create_simple_bullet = cb_create_simple;
    r->create_bullet = cb_create_active;
    r->do_vanish = cb_vanish;
    r->do_change_direction = cb_change_direction;
    r->do_change_speed = cb_change_speed;
    r->do_accel_x = cb_accel_x;
    r->do_accel_y = cb_accel_y;
    r->get_bullet_speed_x = cb_speed_x;
    r->get_bullet_speed_y = cb_speed_y;
}

/* foe.cc: *fe = *foe; 再覆盖出生字段 */
static void copy_spawn(Foe* fe, Foe* parent, int d, int spd, int color)
{
    *fe = *parent;
    fe->px = fe->x = parent->x;
    fe->py = fe->y = parent->y;
    fe->vx = fe->vy = 0;
    fe->mx = fe->my = 0;
    fe->cnt = 0;
    fe->slowMvCnt = 0;
    fe->d = d; fe->spd = spd;
    fe->color = color;
    fe->shapeType = 2;
    /* foe.cc: IKA 模式下弹色收敛到 0/1，自机才能靠换色吸收（含 &1 收尾） */
    if (mode == IKA_MODE) {
        switch (fe->ikaType) {
        case 0: /* IKA_FIX */
        case 1: /* IKA_ALTERNATE */      fe->color--; break;
        case 2: /* IKA_HALF */           if (fe->fireCnt & 1) fe->color--; break;
        default: /* IKA_ALTERNATE_SHOT */ break;
        }
        fe->color &= 1;
    }
}

static void add_foe_normal(Foe* parent, int d, int spd, int color)
{
    Foe* fe;
    int idx;
    if (parent->limiter && parent->limiter->on && parent->spc == BATTERY) return;
    if (parent->morphCnt > 0 && (!parent->morphHalf || (parent->fireCnt & 1))) {
        const BmlParser* mp;
        fe = foe_get_next();
        if (!fe) return;
        copy_spawn(fe, parent, d, spd, color);
        fe->morphCnt--;
        fe->morphRank = bml_f_mul(fe->morphRank, (fix_t)(0.77 * 281474976710656.0));
        idx = fe->morphCnt & (MORPH_PATTERN_MAX - 1);
        /* 关键：morph 换的就是"这个子弹的弹幕"，barrage 索引必须跟着换 ——
         * 否则它后续 createBullet 出来的子子弹会拿 node 索引去查另一个 parser 的树
         * （索引跨 parser 越界，实测在 tick ~1006 段错误）。 */
        fe->barrage = fe->morphBarrage[idx];
        mp = foe_barrage(fe->barrage);
        if (!mp) { foe_mark(fe, BULLET); fe->shapeType = 2; return; }
        idx = foe_index_of(fe);
        runner_setup(idx);
        cmd_init_top(&g_cmd[idx], idx, mp);
        g_cmd_used[idx] = 1;
        foe_mark(fe, ACTIVE_BULLET);
        fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
        if (fe->limiter) fe->limiter->cnt++;
        return;
    }
    fe = foe_get_next();
    if (!fe) return;
    copy_spawn(fe, parent, d, spd, color);
    idx = foe_index_of(fe);
    g_cmd_used[idx] = 0;
    foe_mark(fe, BULLET);
    if (fe->limiter) fe->limiter->cnt++;
}

static void add_foe_active(Foe* parent, int d, int spd, int color, const BmlState* st)
{
    Foe* fe = foe_get_next();
    int idx;
    if (!fe) return;
    copy_spawn(fe, parent, d, spd, color);
    idx = foe_index_of(fe);
    runner_setup(idx);
    g_cmd[idx].count = 1;
    bml_impl_init(&g_cmd[idx].impls[0], foe_barrage(parent->barrage), &g_runner[idx], st);
    g_cmd_used[idx] = 1;
    foe_mark(fe, ACTIVE_BULLET);
    fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
    if (fe->limiter) fe->limiter->cnt++;
}

Foe* foe_add_battery(int x, int y, fix_t rank, int d, int spd, int xReverse,
                     const int* morphBarrage, int morphCnt, int morphHalf,
                     fix_t morphRank, fix_t speedRank, int color,
                     const int* bulletShape, const fix_t* bulletSize,
                     Limiter* limiter, int ikaType, int barrage)
{
    Foe tmpl, *fe;
    int i;
    memset(&tmpl, 0, sizeof(tmpl));
    tmpl.x = x; tmpl.y = y;
    tmpl.rank = rank;
    tmpl.xReverse = xReverse;
    for (i = 0; i < MORPH_PATTERN_MAX; i++)
        tmpl.morphBarrage[i] = morphBarrage ? morphBarrage[i] : 0;
    tmpl.morphCnt = morphCnt;
    tmpl.morphHalf = morphHalf;
    tmpl.morphRank = morphRank;
    tmpl.speedRank = speedRank;
    for (i = 0; i < BULLET_TYPE_NUM; i++) {
        tmpl.morphBulletShape[i] = bulletShape[i];
        tmpl.morphBulletSize[i] = bulletSize[i];
    }
    tmpl.limiter = limiter;
    tmpl.ikaType = ikaType;
    tmpl.barrage = barrage;
    /* 原版 addFoe 开头有 `if (foe->limiter->on && foe->spc == BATTERY) return NULL;`，
     * 但 addFoeBattery 传进来的是未初始化的局部 Foe（spc 未赋值）—— 读未初始化变量，
     * 实战上从不触发。这里刻意不做这个判断。 */
    fe = foe_get_next();
    if (!fe) return NULL;
    copy_spawn(fe, &tmpl, d, spd, color);
    fe->xReverse = xReverse;
    fe->rank = rank;
    {
        int idx = foe_index_of(fe);
        const BmlParser* p = foe_barrage(barrage);
        if (!p) { foe_remove_forced(fe); return NULL; }
        runner_setup(idx);
        cmd_init_top(&g_cmd[idx], idx, p);
        g_cmd_used[idx] = 1;
        foe_mark(fe, BATTERY);
        fe->fireCnt = randN(2);      /* foe.cc: 在 new FoeCommand 之后才 randN(2) */
    }
    if (limiter) limiter->cnt++;
    return fe;
}

/* ---------------------------------------------------------------- 每帧驱动 */
int (*g_foe_ship_hit)(Foe* fe) = 0;   /* foe×自机 交互（碰撞 + IKA/GW，见 foe_sim.h） */



/* foe.cc: clearFoesZako —— 清掉所有非 battery 的 foe（自机死亡后放清屏弹） */

int foe_count_alive(void)
{
    int i, n = 0;
    for (i = 0; i < FOE_MAX; i++) {
        if (!foe_live_flag[i] || foes[i].spc == BATTERY) continue;
        n++;
    }
    return n;
}

void foe_clear_zako(void)

{

    int i;

    for (i = 0; i < FOE_MAX; i++) {

        Foe* fe = &foes[i];

        if (!foe_live_flag[i] || fe->spc == BATTERY) continue;

        foe_remove_forced(fe);

    }

}

int foe_move_all(int tick)
{
    int i, nf = 0;
    g_last_tick = tick;
    for (i = 0; i < FOE_MAX; i++) {
        Foe* fe = &foes[i];
        if (!foe_live_flag[i]) continue;
        if (g_cmd_used[i]) {
            Cmd* c = &g_cmd[i];
            int k;
            if (c->count < 1 || c->count > CMD_MAX_IMPL) {
                fprintf(stderr, "[foe] BAD Cmd.count=%d idx=%d spc=%d tick=%d\n",
                        c->count, i, fe->spc, tick);
                g_cmd_used[i] = 0;
                continue;
            }
            if (fe->spc == BATTERY && cmd_is_end(c)) {
                const BmlParser* p = foe_barrage(fe->barrage);
                if (p) cmd_init_top(c, i, p);
                /* foe.cc: IKA_ALTERNATE(_SHOT) 的电池换弹幕时翻色 */
                if (mode == IKA_MODE && (fe->ikaType == 1 || fe->ikaType == 3)) fe->color ^= 1;
            }
            for (k = 0; k < c->count; k++) bml_impl_run(&c->impls[k]);
            if (fe->spc == NOT_EXIST_TMP) { foe_remove_forced(fe); continue; }
            if (fe->cntTotal < 8 /* LIMITER_VANISH_CNT */ &&
                (fe->spc == ACTIVE_BULLET || fe->spc == BULLET) &&
                fe->limiter && fe->limiter->on) {
                if (getenv("FOE_TRACE"))
                    fprintf(stderr, "[foe] remove limiter idx=%d spc=%d\n", i, fe->spc);
                foe_remove_forced(fe);
                continue;
            }
        }

        fe->cnt++; fe->cntTotal++;
        fe->px = fe->x; fe->py = fe->y;
        {
            /* foe.cc: (int)(( ((sctbl[d]*spd)>>8) + vel.x) * speedRank) */
            int mx0 = (sctbl_get(fe->d) * fe->spd) >> 8;
            int my0 = -((sctbl_get(fe->d + 256) * fe->spd) >> 8);
            fix_t mxq, myq;
            int mx, my;
            mxq = ((fix_t)(mx0 + fe->vx)) * FIX_ONE;
            myq = ((fix_t)(my0 + fe->vy)) * FIX_ONE;
            mxq = bml_f_mul(mxq, fe->speedRank);
            myq = bml_f_mul(myq, fe->speedRank);
            mx = (int)(mxq / FIX_ONE);
            my = (int)(myq / FIX_ONE);
            fe->mx = mx * fe->xReverse;
            fe->my = my;
            fe->x += fe->mx;
            fe->y += my;
        }
        if (fe->spc != BATTERY) {
            int amx = fe->mx < 0 ? -fe->mx : fe->mx;
            int amy = fe->my < 0 ? -fe->my : fe->my;
            if (amx + amy < 64 /* SLOW_MOVE */) {
                if (++fe->slowMvCnt > 60 /* SLOW_MOVE_VANISH_CNT */) {
                    foe_remove_forced(fe);
                    continue;
                }
            } else {
                fe->slowMvCnt = 0;
            }
        }
        /* foe.cc: 命中自机 / IKA 吸收 / GW 反射（放在移动之后、越界移除之前） */
        if (g_foe_ship_hit && fe->spc != BATTERY && g_foe_ship_hit(fe)) {
            foe_remove_forced(fe);
            continue;
        }
        if (fe->px < -FIELD_WIDTH_8 / 2 || fe->px >= FIELD_WIDTH_8 / 2 ||
            fe->py < -FIELD_HEIGHT_8 / 2 || fe->py >= FIELD_HEIGHT_8 / 2) {
            if (getenv("FOE_TRACE"))
                fprintf(stderr, "[foe] remove oob idx=%d spc=%d pos=(%d,%d)\n",
                        i, fe->spc, fe->px, fe->py);
            foe_remove_forced(fe);
            continue;
        }
        nf++;
    }

    interval = 16;
    if (!nowait && nf > processSpeedDownBulletsNum) {
        interval += (nf - processSpeedDownBulletsNum) * 16 / processSpeedDownBulletsNum;
        if (interval > 32) interval = 32;
    }
    return nf;
}
