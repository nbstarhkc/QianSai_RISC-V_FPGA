#include "rr_wide.h"
#ifdef RR_BOARD
#include "rr_board.h"
#endif
/* foe_sim.c — foe 池/驱动（foe.cc + foecommand.cc + genmcr.h 的移植）。
 * 行为与 fix_driver.c 原先的内联版本一致（对拍不回归是硬要求）。
 */
#include "foe_sim.h"
#include "foe_sctbl.h"
#include "foe_tantbl.h"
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
    /* 板端：纯整数。要算 floor(sqrt(x << 48))，x 是 Q16.48（最大 ~2^57），
       N = x<<48 最多 105 位 —— 用 32 位分块的整数开方 + 牛顿迭代（128/64 除法已有）。
       只在 createBoss 里调用几十次，不在热路径。 */
    {
        rr_u128v n, r, q;
        int i;
        n.lo = 0; n.hi = (uint64_t)x;                 /* N = x << 64 的高位部分（先算 sqrt(x)） */
        r.lo = (uint64_t)rr_isqrt64((uint64_t)x);      /* sqrt(x) 的整数近似 */
        r.hi = 0;
        /* 再乘 2^24：目标 = sqrt(x) * 2^24 */
        r.lo <<= 24;
        /* 一次牛顿修正：r = (r + N/r)/2，N = x<<48 */
        n.lo = 0; n.hi = 0;
        {   /* N = x << 48 = (x << 32) << 16，用 128 位表示 */
            uint64_t hi = (uint64_t)x >> 16;          /* x>>16（x<2^57 → hi<2^41） */
            uint64_t lo = (uint64_t)x << 48;          /* 低 64 位 */
            n.hi = hi; n.lo = lo;
        }
        for (i = 0; i < 2; i++) {
            uint64_t qlo;
            if (r.lo == 0) break;
            qlo = rr_u128_div64(n, r.lo, 0);
            r.lo = (r.lo + qlo) >> 1;
        }
        return (fix_t)r.lo;
    }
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


/* ---------------------------------------------------------------- 单位换算 */
int foe_deg_to_unit(fix_t deg)
{
    /* deg*DIV/360 的整数等价：先除 360 再乘 DIV，余数补上，截断方向与 C 相同 */
    int64_t q = deg / 360, r = deg % 360;
    int64_t v = q * DIV + (r * DIV) / 360;
    return ((int)(v / FIX_ONE)) & (DIV - 1);
}

int foe_deg_to_unit_raw(fix_t deg)
{
    int64_t q = deg / 360, r = deg % 360;
    int64_t v = q * DIV + (r * DIV) / 360;
    return (int)(v / FIX_ONE);
}

int foe_spd_to_int(fix_t spd)
{
    return (int)(spd / ((fix_t)1 << 39));
}

fix_t foe_unit_to_deg(int d)
{
    return (fix_t)((int64_t)d * 360 * ((int64_t)1 << 38));
}

fix_t foe_spd_to_fix(int spd)
{
    return (fix_t)((int64_t)spd * ((int64_t)1 << 39));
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
        sctbl[i] = sctbl_tab[i + SC_IDX_BASE];
    foe_init_tantbl();
}

static int sctbl_get(int i) { return sctbl[i]; }

/* degutil.c 的 tantbl（getDeg 用）。构造方式逐字照抄：
 *   d 递增到 (int)(tan(d*6.28/1024)*1024) >= i 为止 */
static int tantbl[1024 + 2];

static void foe_init_tantbl(void)
{
    int i;
    /* 预生成常量表（按 degutil.c 的浮点公式 tan=sin/cos 逐项算出）。
       之前用 sctbl 做整数除法，截断方向相反，1026 项里有 238 项比浮点版大 1
       → 瞄准角系统性偏 ~0.35°，aim 类弹幕方向不对。 */
    for (i = 0; i < 1024 + 2; i++) tantbl[i] = foe_tantbl[i];
}

int sctbl_shared(int i) { return sctbl[i]; }

/* 同一张表的编译期版本：直接读 flash 里的 const 表，不等 foe_init_tables()。
   d2 的 1024 档角度表在 d2_cells_finish() 里烘，而板端启动顺序是
   rr_assets_load() -> ... -> foe_init_tables()，sctbl_raw 那时还是全 0
   （静态零初始化）——用 sctbl_shared 会把整张角度表烘成 0，所有查表的
   绘制（碎片线、光圈、爆炸星…）全部退化。这里与初始化顺序无关。 */
int sctbl_const(int i) { return sctbl_tab[i + SC_IDX_BASE]; }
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
int g_foe_pipe = 0; /* 0 = software (default); 1 = HW mover. Auto-probe off: A/B
                     * showed APB bulk copy makes p50 worse and barely helps peaks. */
#ifndef REG
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#endif
#define FPIPE(o) REG(0xF8100500u+(o))
static int foe_pipe_flush(int nf);
int processSpeedDownBulletsNum = 180;
int interval = 16;
fix_t g_aim_fix = 90 * FIX_ONE;

static int foeIdx = FOE_MAX;
#define CMD_MAX_IMPL 4
typedef struct Cmd {
    BmlImpl  impls[CMD_MAX_IMPL];
    BmlCold  colds[CMD_MAX_IMPL];
    int      count;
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
    else {
        /* Must be zero: runner_setup installs the callback vtable only when
           get_bullet_direction is NULL. */
        memset(g_runner_p, 0, sizeof(BmlRunner) * (size_t)FOE_MAX);
        memset(g_cmd_used_p, 0, (size_t)FOE_MAX);
    }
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
#ifdef RR_SOA
/* Dense list order is observable by draw/diagnostics. Keep swap-last removal,
 * but find its position in O(1); reset count makes stale positions harmless. */
static int16_t foe_live_idx[FOE_MAX];
static uint16_t foe_live_pos[FOE_MAX];
static int16_t foe_n_live;
#ifndef RR_LIVE_LINEAR
#define RR_LIVE_LINEAR 0
#endif
static inline void foe_live_push(int i)
{
    if (i >= 0 && i < FOE_MAX && foe_n_live < FOE_MAX) {
        foe_live_pos[i] = (uint16_t)foe_n_live;
        foe_live_idx[foe_n_live++] = (int16_t)i;
    }
}
static inline void foe_live_drop(int i)
{
    int k, n, tail;
    if (i < 0 || i >= FOE_MAX) return;
    n = foe_n_live;
    if (RR_LIVE_LINEAR) {
        for (k = 0; k < n; k++) if (foe_live_idx[k] == i) break;
    } else {
        k = foe_live_pos[i];
    }
    if (k >= n || foe_live_idx[k] != i) return;
    tail = foe_live_idx[n - 1];
    foe_live_idx[k] = (int16_t)tail;
    foe_live_pos[tail] = (uint16_t)k;
    foe_n_live = (int16_t)(n - 1);
}
#endif
#ifndef RR_SPAWN_BASELINE
/* Allocation observes marks immediately; returning a slot does not reserve it. */
static uint32_t foe_free_bits[FOE_MAX / 32];
static uint32_t foe_free_words;
static void foe_free_set(int i, int available)
{
    unsigned word = (unsigned)i >> 5;
    uint32_t bit = 1u << ((unsigned)i & 31u);
    if (available) {
        foe_free_bits[word] |= bit;
        foe_free_words |= 1u << word;
    } else {
        foe_free_bits[word] &= ~bit;
        if (!foe_free_bits[word]) foe_free_words &= ~(1u << word);
    }
}
static unsigned foe_high_bit(uint32_t bits)
{
    unsigned n = 0;
    if (bits >> 16) { bits >>= 16; n += 16; }
    if (bits >> 8) { bits >>= 8; n += 8; }
    if (bits >> 4) { bits >>= 4; n += 4; }
    if (bits >> 2) { bits >>= 2; n += 2; }
    if (bits >> 1) n++;
    return n;
}
#endif
static inline void foe_mark(Foe* fe, int v)
{
    fe->spc = v;
    foe_live_flag[foe_index_of(fe)] = (uint8_t)(v != NOT_EXIST);
#ifndef RR_SPAWN_BASELINE
    foe_free_set(foe_index_of(fe), v == NOT_EXIST);
#endif
}

void foe_init(void)
{
    int i;
    for (i = 0; i < FOE_MAX; i++) {
        foes[i].spc = NOT_EXIST; foe_live_flag[i] = 0; g_cmd_used[i] = 0;
    }
    foeIdx = FOE_MAX;
#ifndef RR_SPAWN_BASELINE
    for (i = 0; i < FOE_MAX / 32; i++) foe_free_bits[i] = UINT32_MAX;
    foe_free_words = UINT32_MAX;
#endif
}

Foe* foe_get_next(void)
{
#ifdef RR_SPAWN_BASELINE
    int i;
    for (i = 0; i < FOE_MAX; i++) {
        foeIdx--; if (foeIdx < 0) foeIdx = FOE_MAX - 1;
        if (!foe_live_flag[foeIdx]) break;
    }
    if (i >= FOE_MAX) return NULL;
#else
    unsigned start, word;
    uint32_t bits, words;
    if (!foe_free_words) {
        if (foeIdx == FOE_MAX) foeIdx = 0;
        return NULL;
    }
    start = (unsigned)(foeIdx - 1) & (FOE_MAX - 1u);
    word = start >> 5;
    bits = foe_free_bits[word] & (UINT32_MAX >> (31u - (start & 31u)));
    if (!bits) {
        words = foe_free_words & ((1u << word) - 1u);
        if (!words) words = foe_free_words;
        word = foe_high_bit(words);
        bits = foe_free_bits[word];
    }
    foeIdx = (int)(word * 32u + foe_high_bit(bits));
#endif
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
        bml_impl_init(&c->impls[k], &c->colds[k], p, &g_runner[foe_index], &st);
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
    return (fix_t)rr_mul_div((int64_t)(int32_t)rand_msvc(), FIX_ONE, RAND_MAX);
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
    ((Foe*)r->user)->vx = (int)rr_mul_div(ax, COMMAND_SCREEN_VEL_RATE, FIX_ONE);
}
static void cb_accel_y(BmlRunner* r, fix_t ay)
{
    ((Foe*)r->user)->vy = (int)rr_mul_div(ay, COMMAND_SCREEN_VEL_RATE, FIX_ONE);
}
static fix_t cb_speed_x(BmlRunner* r)
{
    return (fix_t)rr_mul_div((int64_t)((Foe*)r->user)->vx, FIX_ONE, COMMAND_SCREEN_VEL_RATE);
}
static fix_t cb_speed_y(BmlRunner* r)
{
    return (fix_t)rr_mul_div((int64_t)((Foe*)r->user)->vy, FIX_ONE, COMMAND_SCREEN_VEL_RATE);
}

static void runner_setup(int idx)
{
    BmlRunner* r = &g_runner[idx];
    if (!r->get_bullet_direction) {
        /* First use of this slot only (arena is zeroed in foe_pools_init). */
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
    r->user = &foes[idx];
#ifdef RR_SPAWN_BASELINE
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
#endif
}

/* Active appearance must track shapeType (draw reads bshape/bsize, not the
   cold arrays). Same numbers as morphBullet*[shapeType] — bit-identical. */
static inline void foe_sync_appearance(Foe* fe)
{
    int t = fe->shapeType;
    if (t < 0) t = 0;
    if (t >= BULLET_TYPE_NUM) t = BULLET_TYPE_NUM - 1;
    fe->bshape = fe->morphBulletShape[t];
    fe->bsize = fe->morphBulletSize[t];
    /* same expression as frame_sim qd_of — must stay in lockstep for bit-identity */
}

/* foe.cc: *fe = *foe; 再覆盖出生字段 */
static void copy_spawn(Foe* fe, Foe* parent, int d, int spd, int color)
{
    if (parent->morphCnt == 0) {
        /* Explosion create-storm: skip morphIdx[8]+morphBarrage[8] (~64 B).
           Draw still needs morphBulletShape/Size — copy those explicitly. */
        fe->xReverse = parent->xReverse;
        fe->cntTotal = parent->cntTotal;
        fe->fireCnt = parent->fireCnt;
        fe->speedRank = parent->speedRank;
        fe->rank = parent->rank;
        fe->morphCnt = 0;
        fe->morphHalf = parent->morphHalf;
        fe->morphType = parent->morphType;
        fe->morphRank = parent->morphRank;
        fe->morphBulletShape[0] = parent->morphBulletShape[0];
        fe->morphBulletShape[1] = parent->morphBulletShape[1];
        fe->morphBulletShape[2] = parent->morphBulletShape[2];
        fe->morphBulletSize[0] = parent->morphBulletSize[0];
        fe->morphBulletSize[1] = parent->morphBulletSize[1];
        fe->morphBulletSize[2] = parent->morphBulletSize[2];
        fe->barrage = parent->barrage;
        fe->ikaType = parent->ikaType;
        fe->limiter = parent->limiter;
        fe->grzRng = parent->grzRng;
    } else {
        *fe = *parent;
    }
    fe->px = fe->x = parent->x;
    fe->py = fe->y = parent->y;
    fe->vx = fe->vy = 0;
    fe->mx = fe->my = 0;
    fe->cnt = 0;
    fe->slowMvCnt = 0;
    fe->d = d; fe->spd = spd;
    fe->color = color;
    fe->shapeType = 2;
    foe_sync_appearance(fe);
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
        if (!mp) { foe_mark(fe, BULLET); fe->shapeType = 2; foe_sync_appearance(fe); return; }
        idx = foe_index_of(fe);
        runner_setup(idx);
        cmd_init_top(&g_cmd[idx], idx, mp);
        g_cmd_used[idx] = 1;
        foe_mark(fe, ACTIVE_BULLET);
        fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
        foe_sync_appearance(fe);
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
    bml_impl_init(&g_cmd[idx].impls[0], &g_cmd[idx].colds[0], foe_barrage(parent->barrage), &g_runner[idx], st);
    g_cmd_used[idx] = 1;
    foe_mark(fe, ACTIVE_BULLET);
    fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
    foe_sync_appearance(fe);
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

uint32_t g_foe_t_bml, g_foe_t_mv;
/* Profiling clock. NEVER call blit2_hal_tick on the host oracle.
 *
 * ROOT CAUSE (desc_hash 81b3d2084fa82a52 -> 43c25cd942d1989f):
 *   tests/gc_host.h:  uint32_t tick(void) { return ++host_time; }
 *   rr_port.c:        blit2_hal_tick() -> tick()
 *   test_rrootage.py compiles with **both** -DRR_BOARD and -DRR_HOST_TEST.
 *   Timing foe_move_all therefore incremented the *simulated* CLINT on every
 *   probe. rr_loop's `delta = now - previous` grew => more logic steps per
 *   display frame => different bullet trajectory => command stream changed
 *   from stage 3 (first stage with live BML/morph).
 *   On the real board blit2_hal_tick *reads* mtime and is side-effect free.
 *   Gate on !RR_HOST_TEST — RR_BOARD alone is not enough.
 */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
#define FOE_PROF_TICK() blit2_hal_tick()
#else
#define FOE_PROF_TICK() (0u)
#endif

int foe_cmd_live(int idx)
{
    Cmd* c;
    int k, n = 0;
    if (idx < 0 || idx >= FOE_MAX) return 0;
    if (!foe_live_flag[idx] || !g_cmd_used[idx]) return 0;
    c = &g_cmd[idx];
    if (c->count < 1 || c->count > CMD_MAX_IMPL) return 0;
    for (k = 0; k < c->count; k++)
        if (!bml_impl_is_end(&c->impls[k])) n++;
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
    /* HW mover left disabled on purpose -- see A/B in HANDOFF. Re-enable only
     * after a design that does not bulk-copy foes[] over APB every frame. */
    g_last_tick = tick;
    { extern int g_bml_turn; g_bml_turn = tick; }
#if defined(RR_SOA) && !defined(RR_PERF_SCAN_BASELINE)
    /* PERF suppresses all BML batteries. Preserve turn/interval publication;
       any unexpected live foe takes the original full ordered update. */
    { extern int g_perf_mode; extern int foe_live_count(void);
      if(g_perf_mode && foe_live_count()==0 && g_foe_pipe!=1) { interval=16; return 0; } }
#endif
    for (i = 0; i < FOE_MAX; i++) {
        Foe* fe = &foes[i];
        if (!foe_live_flag[i]) continue;
        if (g_cmd_used[i]) {
            Cmd* c = &g_cmd[i];
            int k;
            uint32_t t_b0 = FOE_PROF_TICK();
            if (c->count < 1 || c->count > CMD_MAX_IMPL) {
                fprintf(stderr, "[foe] BAD Cmd.count=%d idx=%d spc=%d tick=%d\n",
                        c->count, i, fe->spc, tick);
                g_cmd_used[i] = 0;
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
                continue;
            }
            if (fe->spc == BATTERY && cmd_is_end(c)) {
                const BmlParser* p = foe_barrage(fe->barrage);
                if (p) cmd_init_top(c, i, p);
                /* foe.cc: IKA_ALTERNATE(_SHOT) 的电池换弹幕时翻色 */
                if (mode == IKA_MODE && (fe->ikaType == 1 || fe->ikaType == 3)) fe->color ^= 1;
            }
            for (k = 0; k < c->count; k++) bml_impl_run(&c->impls[k]);
            g_foe_t_bml += FOE_PROF_TICK() - t_b0;
#ifdef RR_WIDE_PROF
            { extern uint32_t g_t_vm; g_t_vm = g_foe_t_bml; } /* 同一口径，报告用 */
#endif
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

        {
        uint32_t t_m0 = FOE_PROF_TICK();
        fe->cnt++; fe->cntTotal++;
        fe->px = fe->x; fe->py = fe->y;
        {
            /* foe.cc: (int)(( ((sctbl[d]*spd)>>8) + vel.x) * speedRank) */
            int mx0 = (sctbl_get(fe->d) * fe->spd) >> 8;
            int my0 = -((sctbl_get(fe->d + 256) * fe->spd) >> 8);
            int mx, my;
            if (fe->speedRank == FIX_ONE) {
                /* Default rank: two 128-bit Q16.48 muls dominate the move loop */
                mx = mx0 + fe->vx;
                my = my0 + fe->vy;
            } else if (fe->speedRank == 0) {
                mx = my = 0;
            } else {
                /* bml_f_mul(m*2^48, r) = round_half_away(m*r*2^48 / 2^48) = m*r
                 * exactly: the product is a multiple of 2^48, so the rounding
                 * never engages (the x1/x0 early-outs give the same values too).
                 * A native 32x64 multiply is therefore bit-identical, and skips
                 * two QMTH APB round trips (82 cycles each, measured) per bullet;
                 * these two calls were ~90% of all Q16.48 muls at stage 34. */
                fix_t mxq = (fix_t)(mx0 + fe->vx) * fe->speedRank;
                fix_t myq = (fix_t)(my0 + fe->vy) * fe->speedRank;
                mx = (int)(mxq / FIX_ONE);
                my = (int)(myq / FIX_ONE);
            }
            fe->mx = mx * fe->xReverse;
            fe->my = my;
            if (g_foe_pipe == 1) { fe->px = fe->x; fe->py = fe->y; }
            else { fe->x += fe->mx; fe->y += fe->my; }
        }
        if (fe->spc != BATTERY) {
            int amx = fe->mx < 0 ? -fe->mx : fe->mx;
            int amy = fe->my < 0 ? -fe->my : fe->my;
            if (amx + amy < 64 /* SLOW_MOVE */) {
                if (++fe->slowMvCnt > 60 /* SLOW_MOVE_VANISH_CNT */) {
                    g_foe_t_mv += FOE_PROF_TICK() - t_m0;
                    foe_remove_forced(fe);
                    continue;
                }
            } else {
                fe->slowMvCnt = 0;
            }
        }
        /* foe.cc: 命中自机 / IKA 吸收 / GW 反射（放在移动之后、越界移除之前）。
         * pipe 开启时位置还在硬件里，碰撞放到 foe_pipe_flush 回写之后，避免改玩法。 */
        if (g_foe_pipe == 1) { g_foe_t_mv += FOE_PROF_TICK() - t_m0; continue; } /* nf 在 flush 里数 */
        if (g_foe_ship_hit && fe->spc != BATTERY && g_foe_ship_hit(fe)) {
            g_foe_t_mv += FOE_PROF_TICK() - t_m0;
            foe_remove_forced(fe);
            continue;
        }
        if (fe->px < -FIELD_WIDTH_8 / 2 || fe->px >= FIELD_WIDTH_8 / 2 ||
            fe->py < -FIELD_HEIGHT_8 / 2 || fe->py >= FIELD_HEIGHT_8 / 2) {
            if (getenv("FOE_TRACE"))
                fprintf(stderr, "[foe] remove oob idx=%d spc=%d pos=(%d,%d)\n",
                        i, fe->spc, fe->px, fe->py);
            g_foe_t_mv += FOE_PROF_TICK() - t_m0;
            foe_remove_forced(fe);
            continue;
        }
        g_foe_t_mv += FOE_PROF_TICK() - t_m0;
        nf++;
        }
    }

    if (g_foe_pipe == 1) nf = foe_pipe_flush(0);
    interval = 16;
    if (!nowait && nf > processSpeedDownBulletsNum) {
        interval += (nf - processSpeedDownBulletsNum) * 16 / processSpeedDownBulletsNum;
        if (interval > 32) interval = 32;
    }
    return nf;
}

/* Stream foes[] through the hardware mover, then finish the software-only
 * side effects (IKA absorb / GW reflect / swept ship hit / oob). Hardware may
 * pre-flag the 8000 AABB reject and clear valid on field oob — never on hit. */
static int foe_pipe_flush(int nf)
{
    unsigned i, j;
    extern int mode;
    /* caller passes 0; this function owns the live count when pipe is on */
    if (g_foe_pipe != 1) return nf;
    for (j = 0; j < FOE_MAX; j += 256) {
        unsigned page = 0;
        FPIPE(0x24) = 0;
        for (i = 0; i < 256; i++) {
            unsigned k = j + i;
            Foe* fe;
            if (k >= FOE_MAX) break;
            fe = &foes[k];
            if (!foe_live_flag[k]) {
                unsigned z; for (z = 0; z < 7; z++) FPIPE(0x28) = 0;
                page++; continue;
            }
            FPIPE(0x28) = (uint32_t)fe->x;
            FPIPE(0x28) = (uint32_t)fe->y;
            FPIPE(0x28) = (uint32_t)fe->mx;
            FPIPE(0x28) = (uint32_t)fe->my;
            FPIPE(0x28) = (fe->xReverse ? 2u : 0u) | 1u;
            FPIPE(0x28) = (uint32_t)fe->px;
            FPIPE(0x28) = (uint32_t)fe->py;
            page++;
        }
        while (page < 256) { unsigned z; for (z = 0; z < 7; z++) FPIPE(0x28) = 0; page++; }
        FPIPE(0x08) = (uint32_t)ship.x;
        FPIPE(0x0c) = (uint32_t)ship.y;
        FPIPE(0x10) = 8000;                 /* player_foe_hit AABB early-out */
        FPIPE(0x14) = (uint32_t)(FIELD_WIDTH_8 / 2);
        FPIPE(0x18) = (uint32_t)(FIELD_HEIGHT_8 / 2);
        FPIPE(0x1c) = 256;
        FPIPE(0x04) = 1;
        while (FPIPE(0x04) & 1u) { }
        FPIPE(0x24) = 0;
        for (i = 0; i < 256; i++) {
            unsigned k = j + i;
            Foe* fe;
            uint32_t nx, ny, fl, px, py;
            if (k >= FOE_MAX) break;
            fe = &foes[k];
            nx = FPIPE(0x2c); ny = FPIPE(0x2c);
            (void)FPIPE(0x2c); (void)FPIPE(0x2c);
            fl = FPIPE(0x2c);
            px = FPIPE(0x2c); py = FPIPE(0x2c);
            if (!foe_live_flag[k]) continue;
            if (!(fl & 1u)) { foe_remove_forced(fe); continue; }
            fe->px = (int)px; fe->py = (int)py;
            fe->x = (int)nx; fe->y = (int)ny;
            /* hw_hit (bit2) is the 8000 AABB early-out only. IKA/GW still need
             * a full player_foe_hit call; NORMAL can skip the certain miss. */
            if (mode != 0 || (fl & 4u)) {
                if (g_foe_ship_hit && fe->spc != BATTERY && g_foe_ship_hit(fe)) {
                    foe_remove_forced(fe);
                    continue;
                }
            }
            if (fe->px < -FIELD_WIDTH_8 / 2 || fe->px >= FIELD_WIDTH_8 / 2 ||
                fe->py < -FIELD_HEIGHT_8 / 2 || fe->py >= FIELD_HEIGHT_8 / 2) {
                foe_remove_forced(fe);
                continue;
            }
            nf++;
        }
    }
    return nf;
}
