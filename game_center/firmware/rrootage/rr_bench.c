/* rr_bench.c — 固定弹幕压测：12 电池 × 精选弹幕，自机钉死。
 *
 * 可复现性三条（缺一不可，改场景必须同步改这里的注释）：
 *   1. foe_set_seed + foe_srand_msvc 固定；g_aim_use_player=0 用 g_aim_fix，
 *      否则瞄准向量随自机位置漂，$rand 消耗序列会变。
 *   2. 电池位置/弹幕 id/morph/形态全部写死，不走 boss 的 randN 表。
 *   3. 自机位置写死 + invCnt 钉死，不消费输入。
 * 场景 hash 打在 RRBN 里；优化前后必须相同，变了就是改了负载（不是性能回归）。
 */
#include "rr_bench.h"
#include "rr_wide.h"
#ifdef RR_BOARD
#include "rr_board.h"
#endif
#include "foe_sim.h"
#include "player_sim.h"
#include "shot_sim.h"

#include <string.h>

extern void frag_init(void);
extern int mode;

static int s_on;
static int s_frames, s_steps;
static uint32_t s_foe_mx[3];          /* 最差 3 帧 foe ticks */
static uint32_t s_tot_mx[3];          /* 最差 3 帧 foe+其它逻辑 ticks（调用方并入） */
static uint32_t s_nf_mx[3];
static uint32_t s_foe_sum, s_foe_n;
static int s_nf_sum;
static int s_n_impl;
static uint64_t s_hash = 1469598103934665603ULL;

static fix_t BQ(double v) { return (fix_t)(v * 281474976710656.0); }

static void bh(uint64_t v)
{
    s_hash = (s_hash ^ v) * 1099511628211ULL;
}

/* 压测弹幕：覆盖 way 风暴、圆周、boss 级长 action、多段 changeDir。
 * 下标是 foe_load_barrage 顺序（barrage_table.h 的 68 项），写死避免随机。 */
static const int k_barrage[] = {
    0,  /* 22way */
    1,  /* 57way */
    2,  /* 88way */
    3,  /* allround */
    4,  /* beewinder */
    7,  /* growround */
    12, /* [daiouzyou] r1 boss 1 */
    14, /* [Guwange] circle fire */
    15, /* [ketsui] rockets */
    16, /* [Progear] wave */
    25, /* reversible nwroll 一带 */
    40, /* 其后类型混搭 */
};
#define K_N ((int)(sizeof(k_barrage)/sizeof(k_barrage[0])))
/* 风暴规模：1..K_N 个电池。'c' 键循环，用来扫弹数 vs 帧时曲线。 */
int bench_nbat = K_N;

/* 12 电池：上半场一字排开 + 两侧，自机在下半场中央，形成全屏覆盖。 */
static const int k_bx[K_N] = {
    -14000, -7000, 0, 7000, 14000, -18000,
    18000, -10000, 10000, -3500, 3500, 0
};
static const int k_by[K_N] = {
    -20000, -24000, -28000, -24000, -20000, -16000,
    -16000, -30000, -30000, -34000, -34000, -36000
};

void rr_bench_start(void)
{
    int i, shape[3], count;
    extern uint32_t g_foe_t_bml, g_foe_t_mv;
    fix_t size[3];
    int morph[K_N];

    g_foe_t_bml = g_foe_t_mv = 0;

    s_on = 1;
    s_frames = s_steps = 0;
    s_foe_sum = s_foe_n = 0;
    s_nf_sum = 0;
    s_n_impl = 0;
    s_hash = 1469598103934665603ULL;
    memset(s_foe_mx, 0, sizeof(s_foe_mx));
    memset(s_tot_mx, 0, sizeof(s_tot_mx));
    memset(s_nf_mx, 0, sizeof(s_nf_mx));

    /* 世界清干净：与 rr_begin_stage 同口径，但不 createBoss（电池自管）。
     * 弹幕移动/碰撞/命中共走原版 foe_move_all + player_foe_hit，一行不改。
     * 无敌只钉 ship.invCnt —— 与原版开局 240 帧无敌完全同一条路径：
     *   player_foe_hit 仍做扫掠判定并 return 1（弹会被吃掉），
     *   player_destroy 见 invCnt>0 直接 return（不掉命、不清屏、不 gameOver）。
     * 瞄准仍是原版 getPlayerDeg（自机钉死后向量固定，$rand 序列可复现）。 */
    foe_init();
    frag_init();
    initShots();
    player_init(mode);
    lives = 99;
    gameOver = 0;
    shipUsed = 0;
    ship.x = 0;
    ship.y = FIELD_HEIGHT_8 / 5 * 3;          /* 下半场中央 */
    ship.invCnt = 0x3fffffff;
    g_aim_use_player = 1;                      /* 原版瞄准自机；位置钉死 ⇒ 可复现 */
    nowait = 0;                                /* 原版 interval 降速逻辑保留 */

    foe_set_seed(34u);
    foe_srand_msvc(0xC0FFEE01u);

    shape[0] = 0; shape[1] = 1; shape[2] = 0;
    size[0] = BQ(0.4); size[1] = BQ(0.36); size[2] = BQ(0.3);
    memset(morph, 0, sizeof(morph));

    count = foe_barrage_count();
    /* 风暴规模可调：只生成前 bench_nbat 个电池。每个电池的弹量不同，密度
       不是线性的，所以曲线一律用遥测里 bullets= 的实际值，而不是 nbat。 */
    if (bench_nbat < 1) bench_nbat = 1;
    if (bench_nbat > K_N) bench_nbat = K_N;
    for (i = 0; i < bench_nbat; i++) {
        int br = k_barrage[i];
        Foe* fe;
        if (count > 0) br = br % count;
        else br = 0;
        /* morphCnt=0：简单子弹路径 + 自身 barrage 的 ACTIVE 子弹由 BML create 出。
         * 半数开 morph，逼出 copy_spawn 全量拷贝与 morph 换弹幕。 */
        fe = foe_add_battery(k_bx[i], k_by[i],
                             (i & 1) ? BQ(1.0) : BQ(1.25),  /* rank 略高，发得更密 */
                             512, 0,
                             (i & 1) ? 1 : -1,
                             morph, (i & 2) ? 2 : 0, 0,
                             BQ(0.9), BQ(1.0),
                             i & 3, shape, size,
                             0, 0, br);
        bh((uint64_t)(uint32_t)br);
        bh((uint64_t)(uint32_t)k_bx[i]);
        bh((uint64_t)(uint32_t)k_by[i]);
        (void)fe;
        if (fe) {
            bh((uint64_t)(unsigned)fe->spc);
            bh((uint64_t)(unsigned)fe->cntTotal);
        }
    }
    rr_printf("[rr] BENCH start n=%d/%d aim=270 seed=34 hash=%08x%08x\n",
              bench_nbat, K_N, (unsigned)(s_hash >> 32), (unsigned)s_hash);
}

/* PERF 测试模式：把 Boss 的电池强制到定制 BML 程序上。
 *
 * 程序 68..70 是 PC 端编译、追加进 barrage.bin 的 perf 目录 BML
 * （game_center/scripts/add_perf_barrages.py）。Boss 的结构、rank、电池布局、
 * 移动、HUD 全部保持正常关卡那一套，只有 setFoeBattery 选中的弹幕程序被替换。
 *
 * T1/T3 的“颜色循环 / 形状尺寸交替”在绘制时按弹的池序分配（g_perf_look），
 * 所以同一条发射器就能给出同屏质量差异，不需要为了颜色多开电池——数量变量
 * 和外观变量因此是隔离的。
 *
 * 弹的生成、运动、出屏消失全部由 BML + foe_move_all 负责，和正常关卡一致。 */
int g_perf_program = -1;    /* forced barrage index; -1 = normal stage */
int g_perf_look;            /* 0=off 1=4-color cycle 2=shape/size mix */
unsigned g_perf_look_n;     /* per-frame drawn-bullet counter (pool order) */
typedef struct { const char* name; int program; int look_mode; } PerfTier;
static const PerfTier perf_tiers[5] = {
    { "T0 RING",  68, 0 },
    { "T1 COLOR", 68, 1 },
    { "T2 ROT",   69, 0 },
    { "T3 MIX",   69, 2 },
    { "T4 SPLIT", 70, 0 },
};
const char* rr_perf_tier_name(int tier)
{
    if (tier < 0 || tier > 4) tier = 0;
    return perf_tiers[tier].name;
}
void rr_perf_apply(int tier)
{
    if (tier < 0) {
        g_perf_program = -1;
        g_perf_look = 0;
        g_perf_look_n = 0;
        return;
    }
    if (tier > 4) tier = 4;
    g_perf_program = perf_tiers[tier].program;
    g_perf_look = perf_tiers[tier].look_mode;
    g_perf_look_n = 0;
}
int rr_bench_active(void) { return s_on; }

void rr_bench_stop(void)
{
    if (s_on) rr_bench_report();
    s_on = 0;
}

static void push_top3(uint32_t arr[3], uint32_t v)
{
    int i;
    if (v <= arr[2]) return;
    if (v > arr[0]) { arr[2] = arr[1]; arr[1] = arr[0]; arr[0] = v; return; }
    if (v > arr[1]) { arr[2] = arr[1]; arr[1] = v; return; }
    arr[2] = v;
}

void rr_bench_step(uint32_t foe_ticks, int nf, int n_impl)
{
    if (!s_on) return;
    s_steps++;
    s_foe_sum += foe_ticks;
    s_foe_n++;
    s_nf_sum += nf;
    s_n_impl += n_impl;
    push_top3(s_foe_mx, foe_ticks);
    push_top3(s_nf_mx, (uint32_t)nf);
    /* 只 hash 负载形态（弹数/impl 数），**不要** hash 墙钟。
     * 步数固定为 RR_BENCH_STEPS：墙钟定时会因掉帧跑出 639/640 步，hash 必漂。 */
    bh((uint64_t)(uint32_t)nf);
    bh((uint64_t)(uint32_t)n_impl);
    if (s_steps >= RR_BENCH_STEPS) rr_bench_report();
}

void rr_bench_report(void)
{
    uint32_t f3, n3, bml, mv;
    extern uint32_t g_foe_t_bml, g_foe_t_mv;
    if (!s_foe_n) {
        rr_printf("RRBN empty\n");
        return;
    }
    bml = g_foe_t_bml / 100u / (s_foe_n ? s_foe_n : 1u);
    mv  = g_foe_t_mv  / 100u / (s_foe_n ? s_foe_n : 1u);
    f3 = (s_foe_mx[0] + s_foe_mx[1] + s_foe_mx[2]) / 3u;
    n3 = ((uint32_t)s_nf_mx[0] + (uint32_t)s_nf_mx[1] + (uint32_t)s_nf_mx[2]) / 3u;
    /* ticks→µs：CLINT 10 ns/tick，/100 */
    /* shipUsed 应为 0、lives 保持 99：说明 player_destroy 被 invCnt 挡住。
     * 碰撞仍生效的旁证：nf 会随命中/出界下降，且 hash 对 nf 敏感。 */
    rr_printf("RRBN steps=%d foe_w3_us=%u foe_mx_us=%u foe_p50_us=%u bml_us=%u mv_us=%u nf_w3=%u nf_p50=%u impl=%d used=%d lives=%d hash=%08x%08x\n",
              s_steps,
              f3 / 100u, s_foe_mx[0] / 100u,
              (s_foe_n ? (s_foe_sum / s_foe_n) : 0u) / 100u,
              bml, mv,
              n3, (s_foe_n ? (uint32_t)(s_nf_sum / (int)s_foe_n) : 0u),
              s_n_impl, shipUsed, lives,
              (unsigned)(s_hash >> 32), (unsigned)s_hash);
}

uint64_t rr_bench_hash(void) { return s_hash; }
