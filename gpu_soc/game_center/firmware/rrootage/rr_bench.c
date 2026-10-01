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
#include "bml_vm.h"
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
/* Per-step worst-3 for the two halves of foe_move_all. Averages alone cannot
   say whether the explosion spike lives in the BulletML VM (compute + VM state
   locality) or in the movement scan (memory locality over the Foe pool). */
static uint32_t s_bml_mx[3], s_mv_mx[3];
static uint32_t s_bml_step[8];   /* max bml us/step by step index within the frame */
/* Operation counts captured in the same step as each per-index bml maximum, so a
   spike can be attributed to an event (create storm, barrage switch) instead of
   guessed at from the mean. */
static uint32_t s_sp_create[8], s_sp_changes[8], s_sp_nodes[8], s_sp_scan[8],
                s_sp_nf[8], s_sp_impl[8];
/* bml_impl_run 内部桶（口径见 bml_vm.c 的 BML_PROF_TICK 注释）：与 s_sp_* 一样，
 * 只记「产生该步最大 bml 的那一步」，用 tick 增量对比同一场景内的不同步。 */
typedef struct BmlSplit {
    uint32_t t_idle0, t_idle1, t_act, t_chg, t_sub;
    uint32_t n_idle0, n_idle1, n_act, n_chg, n_sub;
    uint32_t t_scan, t_spawn, t_init;
    uint32_t n_scan, n_spawn, n_init;
    /* bml_run_sub 内部：迭代数 / bml_next 调用数 / 走慢回退的次数 */
    uint32_t n_iter, n_next, n_nf;
    uint32_t n_fx;   /* fx_eval 调用数（公式池递归深度探针） */
} BmlSplit;
static BmlSplit s_sp_split[8];
static BmlSplit s_split_prev;
static uint32_t s_bml_prev, s_mv_prev;
static uint32_t s_cc_create, s_cc_changes, s_cc_nodes, s_cc_scan;
static uint32_t s_foe_sum, s_foe_n;
static int s_nf_sum;
static int s_n_impl;
extern void rr_replay_reset(void);
static uint64_t s_hash = 1469598103934665603ULL;
static uint64_t s_replay_prev;
static uint32_t s_replay_prev_n;
static int      s_replay_match = -1;   /* -1 无前轮；1 一致；0 分叉 */

static fix_t BQ(double v) { return (fix_t)(v * 281474976710656.0); }

static void bh(uint64_t v)
{
    s_hash = (s_hash ^ v) * 1099511628211ULL;
}

static BmlSplit bml_split_now(void)
{
    extern uint32_t g_bml_t_idle0, g_bml_t_idle1, g_bml_t_act, g_bml_t_chg, g_bml_t_sub;
    extern uint32_t g_bml_n_idle0, g_bml_n_idle1, g_bml_n_act, g_bml_n_chg, g_bml_n_sub;
    extern uint32_t g_bml_t_init, g_bml_n_init;
    extern uint32_t g_foe_t_scan, g_foe_n_scan, g_foe_t_spawn, g_foe_n_spawn;
    extern uint32_t g_bml_n_iter, g_bml_n_next, g_bml_n_nf;
    extern uint32_t g_bml_n_fx;
    BmlSplit b;
    b.t_idle0 = g_bml_t_idle0; b.t_idle1 = g_bml_t_idle1; b.t_act = g_bml_t_act;
    b.t_chg = g_bml_t_chg;     b.t_sub = g_bml_t_sub;
    b.n_idle0 = g_bml_n_idle0; b.n_idle1 = g_bml_n_idle1; b.n_act = g_bml_n_act;
    b.n_chg = g_bml_n_chg;     b.n_sub = g_bml_n_sub;
    b.t_scan = g_foe_t_scan;   b.t_spawn = g_foe_t_spawn; b.t_init = g_bml_t_init;
    b.n_scan = g_foe_n_scan;   b.n_spawn = g_foe_n_spawn; b.n_init = g_bml_n_init;
    b.n_iter = g_bml_n_iter;   b.n_next = g_bml_n_next;   b.n_nf = g_bml_n_nf;
    b.n_fx = g_bml_n_fx;
    return b;
}

static BmlSplit bml_split_diff(BmlSplit a, BmlSplit b)
{
    BmlSplit d;
    d.t_idle0 = b.t_idle0 - a.t_idle0; d.t_idle1 = b.t_idle1 - a.t_idle1;
    d.t_act = b.t_act - a.t_act;       d.t_chg = b.t_chg - a.t_chg;
    d.t_sub = b.t_sub - a.t_sub;
    d.n_idle0 = b.n_idle0 - a.n_idle0; d.n_idle1 = b.n_idle1 - a.n_idle1;
    d.n_act = b.n_act - a.n_act;       d.n_chg = b.n_chg - a.n_chg;
    d.n_sub = b.n_sub - a.n_sub;
    d.t_scan = b.t_scan - a.t_scan;    d.t_spawn = b.t_spawn - a.t_spawn;
    d.t_init = b.t_init - a.t_init;
    d.n_scan = b.n_scan - a.n_scan;    d.n_spawn = b.n_spawn - a.n_spawn;
    d.n_init = b.n_init - a.n_init;
    d.n_iter = b.n_iter - a.n_iter;    d.n_next = b.n_next - a.n_next;
    d.n_nf = b.n_nf - a.n_nf;
    d.n_fx = b.n_fx - a.n_fx;
    return d;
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

/* 12 电池：上半场一字排开 + 两侧，自机在下半场中央，形成全屏覆盖。 */
static const int k_bx[K_N] = {
    -14000, -7000, 0, 7000, 14000, -18000,
    18000, -10000, 10000, -3500, 3500, 0
};
static const int k_by[K_N] = {
    -20000, -24000, -28000, -24000, -20000, -16000,
    -16000, -30000, -30000, -34000, -34000, -36000
};

/* PER1 只能两步读：先读一次锁存索引，再读才返回值。p00=引擎忙 p05=等AR发出
 * p15=共享读间隙 p1b=等写响应；elapsed 在偏移 8 直接读。开一次、记一次快照，
 * 报告时做差 —— 这就是「内存那条路还剩多少空」的答案。 */
static uint32_t per1_rd(unsigned idx)
{
    volatile uint32_t* base = (volatile uint32_t*)0xf8100200u;
    (void)base[4u + idx];
    return base[4u + idx];
}
static uint32_t s_p00, s_p05, s_p15, s_p1b, s_el;
void rr_bench_start(void)
{
    {   volatile uint32_t* base = (volatile uint32_t*)0xf8100200u;
        base[1] = 1u;
        s_el = base[2];
        s_p00 = per1_rd(0); s_p05 = per1_rd(5);
        s_p15 = per1_rd(0x15); s_p1b = per1_rd(0x1b);
    }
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
    {   /* 重放对照：上一轮 spawn 轨迹哈希存 prev，本轮结束时逐位比对 */
        extern uint64_t g_replay_hash; extern uint32_t g_replay_n;
        extern uint64_t s_replay_prev; extern uint32_t s_replay_prev_n;
        if (s_replay_prev_n) {
            s_replay_match = (s_replay_prev == g_replay_hash &&
                              s_replay_prev_n == g_replay_n) ? 1 : 0;
        }
        s_replay_prev = g_replay_hash;
        s_replay_prev_n = g_replay_n;
        rr_replay_reset();
    }
    memset(s_foe_mx, 0, sizeof(s_foe_mx));
    memset(s_tot_mx, 0, sizeof(s_tot_mx));
    memset(s_nf_mx, 0, sizeof(s_nf_mx));
    memset(s_bml_mx, 0, sizeof(s_bml_mx));
    memset(s_bml_step, 0, sizeof(s_bml_step));
    memset(s_sp_create, 0, sizeof(s_sp_create));
    memset(s_sp_changes, 0, sizeof(s_sp_changes));
    memset(s_sp_nodes, 0, sizeof(s_sp_nodes));
    memset(s_sp_scan, 0, sizeof(s_sp_scan));
    memset(s_sp_nf, 0, sizeof(s_sp_nf));
    memset(s_sp_impl, 0, sizeof(s_sp_impl));
    memset(s_sp_split, 0, sizeof(s_sp_split));
    s_split_prev = bml_split_now();
    { extern uint32_t g_c_create, g_c_changes, g_c_nodes, g_c_slotscan;
      s_cc_create = g_c_create; s_cc_changes = g_c_changes;
      s_cc_nodes = g_c_nodes; s_cc_scan = g_c_slotscan; }
    memset(s_mv_mx, 0, sizeof(s_mv_mx));
    { extern uint32_t g_foe_t_bml, g_foe_t_mv;
      s_bml_prev = g_foe_t_bml; s_mv_prev = g_foe_t_mv; }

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
    /* nowait 已随 >600 半速慢动作机制一起删除（2026-09-28）：步长恒 16 ms。 */

    foe_set_seed(34u);
    foe_srand_msvc(0xC0FFEE01u);

    shape[0] = 0; shape[1] = 1; shape[2] = 0;
    size[0] = BQ(0.4); size[1] = BQ(0.36); size[2] = BQ(0.3);
    memset(morph, 0, sizeof(morph));

    count = foe_barrage_count();
    for (i = 0; i < K_N; i++) {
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
    rr_printf("[rr] BENCH start n=%d aim=270 seed=34 hash=%08x%08x\n",
              K_N, (unsigned)(s_hash >> 32), (unsigned)s_hash);
}

int rr_bench_active(void) { return s_on; }

void rr_bench_stop(void)
{
    if (s_on) rr_bench_report();
    s_on = 0;
}

static void push_top3(uint32_t arr[3], uint32_t v)
{
    if (v <= arr[2]) return;
    if (v > arr[0]) { arr[2] = arr[1]; arr[1] = arr[0]; arr[0] = v; return; }
    if (v > arr[1]) { arr[2] = arr[1]; arr[1] = v; return; }
    arr[2] = v;
}

void rr_bench_step(uint32_t foe_ticks, int nf, int n_impl, unsigned step_idx)
{
    extern uint32_t g_foe_t_bml, g_foe_t_mv;
    extern uint32_t g_c_create, g_c_changes, g_c_nodes, g_c_slotscan;
    uint32_t db, dm;
    if (!s_on) return;
    s_steps++;
    db = g_foe_t_bml - s_bml_prev; s_bml_prev = g_foe_t_bml;
    dm = g_foe_t_mv  - s_mv_prev;  s_mv_prev  = g_foe_t_mv;
    push_top3(s_bml_mx, db);
    {   unsigned si = step_idx < 8u ? step_idx : 7u;
        BmlSplit cur = bml_split_now();
        if (db > s_bml_step[si]) {
            uint32_t cc = g_c_create, ch = g_c_changes, nd = g_c_nodes, sc = g_c_slotscan;
            s_bml_step[si] = db;
            s_sp_create[si] = cc - s_cc_create;   s_sp_changes[si] = ch - s_cc_changes;
            s_sp_nodes[si] = nd - s_cc_nodes;     s_sp_scan[si] = sc - s_cc_scan;
            s_sp_nf[si] = (uint32_t)nf;           s_sp_impl[si] = (uint32_t)n_impl;
            s_sp_split[si] = bml_split_diff(s_split_prev, cur);   /* cur - prev */
        }
        s_cc_create = g_c_create; s_cc_changes = g_c_changes;
        s_cc_nodes = g_c_nodes;   s_cc_scan = g_c_slotscan;
        s_split_prev = cur; }
    push_top3(s_mv_mx, dm);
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
    /* 满步数就报告并**结束**压测。只报告不清 s_on 会让 rr_bench_active() 一直为真，
     * 主循环便持续执行 player_set_input(0,0,1) + ship.invCnt=0x3fffffff：玩家进关卡后
     * 自机被钉死不动、强制开火且无敌。先清标志再报告，这样之后按 'y'/'q' 不会再报一次。 */
    if (s_steps >= RR_BENCH_STEPS) { s_on = 0; rr_bench_report(); }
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
    rr_printf("RRBN steps=%d foe_w3_us=%u foe_mx_us=%u foe_p50_us=%u bml_us=%u mv_us=%u"
              " bml_w3_us=%u mv_w3_us=%u bml_mx_us=%u mv_mx_us=%u"
              " nf_w3=%u nf_p50=%u impl=%d used=%d lives=%d hash=%08x%08x\n",
              s_steps,
              f3 / 100u, s_foe_mx[0] / 100u,
              (s_foe_n ? (s_foe_sum / s_foe_n) : 0u) / 100u,
              bml, mv,
              (s_bml_mx[0] + s_bml_mx[1] + s_bml_mx[2]) / 3u / 100u,
              (s_mv_mx[0] + s_mv_mx[1] + s_mv_mx[2]) / 3u / 100u,
              s_bml_mx[0] / 100u, s_mv_mx[0] / 100u,
              n3, (s_foe_n ? (uint32_t)(s_nf_sum / (int)s_foe_n) : 0u),
              s_n_impl, shipUsed, lives,
              (unsigned)(s_hash >> 32), (unsigned)s_hash);
    {   extern uint64_t g_replay_hash; extern uint32_t g_replay_n;
        rr_printf("RRRP prev=%08x%08x cur=%08x%08x n=%u match=%d\n",
                  (unsigned)(s_replay_prev>>32),(unsigned)s_replay_prev,
                  (unsigned)(g_replay_hash>>32),(unsigned)g_replay_hash,
                  g_replay_n, s_replay_match);
    }
    rr_printf("RRBS bml_s0=%u bml_s1=%u bml_s2=%u bml_s3=%u bml_s4=%u bml_s5=%u"
              " bml_s6=%u bml_s7=%u\n",
              s_bml_step[0] / 100u, s_bml_step[1] / 100u, s_bml_step[2] / 100u,
              s_bml_step[3] / 100u, s_bml_step[4] / 100u, s_bml_step[5] / 100u,
              s_bml_step[6] / 100u, s_bml_step[7] / 100u);
    {   unsigned k;
        for (k = 0; k < 8u; k++) {
            if (!s_bml_step[k]) continue;
            rr_printf("RRBX s%u bml_us=%u create=%u changes=%u nodes=%u scan=%u nf=%u impl=%u\n",
                      k, s_bml_step[k] / 100u, s_sp_create[k], s_sp_changes[k],
                      s_sp_nodes[k], s_sp_scan[k], s_sp_nf[k], s_sp_impl[k]);
            /* 同一只记在「该步最大 bml」上的分层拆分：
             *   idle0/idle1/act 互不重叠，加起来 ≈ 这段里 bml_impl_run 的净时间；
             *   chg 与 sub 分别是 idle1/act 里的子集（chg 也含 act 路径那次调用）。
             * 池满时若 idle0 的「每调用」成本跟着涨，就是记录 locality；
             * 若 act 的调用数/成本涨，才是真的在干活。 */
            rr_printf("RRBY s%u idle0_us=%u idle1_us=%u act_us=%u chg_us=%u sub_us=%u"
                      " n_idle0=%u n_idle1=%u n_act=%u n_chg=%u n_sub=%u"
                      " scan_us=%u n_scan=%u spawn_us=%u n_spawn=%u init_us=%u n_init=%u\n",
                      k, s_sp_split[k].t_idle0 / 100u, s_sp_split[k].t_idle1 / 100u,
                      s_sp_split[k].t_act / 100u, s_sp_split[k].t_chg / 100u,
                      s_sp_split[k].t_sub / 100u, s_sp_split[k].n_idle0,
                      s_sp_split[k].n_idle1, s_sp_split[k].n_act,
                      s_sp_split[k].n_chg, s_sp_split[k].n_sub,
                      s_sp_split[k].t_scan / 100u, s_sp_split[k].n_scan,
                      s_sp_split[k].t_spawn / 100u, s_sp_split[k].n_spawn,
                      s_sp_split[k].t_init / 100u, s_sp_split[k].n_init);
            /* 判据：sub_us 到底是「步数多」还是「每步贵」。
             *   iter/n_sub = 一次派发走几个节点
             *   sub_us/iter = 每个节点多少 us（≈30 cycle/us 时是一次 cache miss）
             *   nf/n_next  = bml_next 里走 O(childCount) 回退的比例 */
            rr_printf("RRBW s%u iter=%u n_next=%u n_nf=%u n_fx=%u\n",
                      k, s_sp_split[k].n_iter, s_sp_split[k].n_next, s_sp_split[k].n_nf,
                      s_sp_split[k].n_fx);
        }
    }
    /* 按节点类型分桶：RRBW 证明一个节点 1,870 周期，这里看钱花在哪一类节点上。 */
    {   extern uint32_t g_bml_t_name[], g_bml_n_name[];
        static const char* const nmv[] = {"bullet","action","fire","changeDir",
            "changeSpeed","accel","wait","repeat","bulletRef","actionRef","fireRef",
            "vanish","horizontal","vertical","term","times","direction","speed",
            "param","bulletml"};
        unsigned i;
        for (i = 0; i < 20u; i++)
            if (g_bml_n_name[i])
                rr_printf("RRBT %s n=%u us=%u us_per=%u\n", nmv[i], g_bml_n_name[i],
                          g_bml_t_name[i] / 100u,
                          g_bml_t_name[i] / 100u / g_bml_n_name[i]);
    }
    /* 自证不变量：位图影子与 foe_live_flag[] 逐槽一致（必须为 0）。 */
    {   extern int foe_busy_mismatch(void);
        extern uint32_t g_c_slotscan;
        rr_printf("RRSZ foe=%u state=%u ref=%u impl=%u cold=%u hot=%u\n",
              (unsigned)sizeof(Foe), (unsigned)sizeof(BmlState),
              (unsigned)sizeof(BmlRefEntry), (unsigned)sizeof(BmlImpl), (unsigned)sizeof(BmlCold),
              (unsigned)sizeof(BmlHot));
    }
    {   extern uint32_t g_sp_t_alloc, g_sp_t_copy, g_sp_t_vminit, g_sp_n_morph, g_sp_n_simple, g_sp_children;
        rr_printf("RRSP alloc_us=%u copy_us=%u vminit_us=%u morph=%u simple=%u children=%u\n",
                  g_sp_t_alloc / 100u, g_sp_t_copy / 100u, g_sp_t_vminit / 100u,
                  g_sp_n_morph, g_sp_n_simple, g_sp_children);
    }
    /* RRBD：ref/repeat 栈深与 nn 的运行时分布（RRSZ 的 1,720 B 里 74% 是
     * refStack[16]×80 —— 这行决定 BmlCold 定长能砍到几）。静态上界（离线
     * bml_stack_static.py）：ref ≤2、repeat ≤2、nn ≤4、零递归。板上若
     * refmx/repmx ≤2 且 nnmx ≤4，refStack[4]×params[4] 即可，冷区 −70%。
     * rd=[…] 是"新深度恰为 k"的 push 次数（k=0 表层），rp=[…] 同理。 */
    {   extern uint32_t g_bml_hist_refd[], g_bml_hist_repd[], g_bml_hist_nn[];
        extern uint32_t g_bml_ref_mx, g_bml_rep_mx, g_bml_nn_mx, g_bml_pid_over;
        rr_printf("RRBD refmx=%u repmx=%u nnmx=%u over=%u"
                  " rd=[%u %u %u %u %u %u %u] rp=[%u %u %u %u %u %u %u]"
                  " nn=[%u %u %u %u %u %u %u %u %u]\n",
                  g_bml_ref_mx, g_bml_rep_mx, g_bml_nn_mx, g_bml_pid_over,
                  g_bml_hist_refd[0], g_bml_hist_refd[1], g_bml_hist_refd[2],
                  g_bml_hist_refd[3], g_bml_hist_refd[4], g_bml_hist_refd[5],
                  g_bml_hist_refd[6],
                  g_bml_hist_repd[0], g_bml_hist_repd[1], g_bml_hist_repd[2],
                  g_bml_hist_repd[3], g_bml_hist_repd[4], g_bml_hist_repd[5],
                  g_bml_hist_repd[6],
                  g_bml_hist_nn[0], g_bml_hist_nn[1], g_bml_hist_nn[2],
                  g_bml_hist_nn[3], g_bml_hist_nn[4], g_bml_hist_nn[5],
                  g_bml_hist_nn[6], g_bml_hist_nn[7], g_bml_hist_nn[8]);
    }
    /* RRBF：公式求值总账（bullet/fire 45 µs 里未定位的 63% 的头号嫌疑——
     * fx_eval 逐层摸冷区 im->cold->params）。对照法：fx_us 对 RRBT 的
     * bullet+fire us；n_num/n_fx 看每次求值摸多少公式节点。 */
    {   extern uint32_t g_bml_t_num, g_bml_n_num, g_bml_n_fx;
        rr_printf("RRBF fx_us=%u n_num=%u n_fx=%u\n",
                  g_bml_t_num / 100u, g_bml_n_num, g_bml_n_fx);
    }
    /* RRBH：Q16.48 乘除的全调用点计时（板端实际路径：QMTH/APB 或软件兜底）。
     * 与 RRBF 对照：(mul_us+div_us)/fx_us = 公式求值里乘除的占比 ——
     * 占比高才值得把 QMTH 从 APB(82 周期税) 迁到 CFU 自定义指令。 */
    {   extern uint32_t g_fmul_t, g_fmul_n, g_fdiv_t, g_fdiv_n;
        extern int bml_use_qmth;
        rr_printf("RRBH mode=%d mul_us=%u n_mul=%u div_us=%u n_div=%u\n",
                  bml_use_qmth, g_fmul_t / 100u, g_fmul_n, g_fdiv_t / 100u, g_fdiv_n);
    }
    {   volatile uint32_t* base = (volatile uint32_t*)0xf8100200u;
        uint32_t el = base[2] - s_el;
        uint32_t p00 = per1_rd(0) - s_p00, p05 = per1_rd(5) - s_p05;
        uint32_t p15 = per1_rd(0x15) - s_p15, p1b = per1_rd(0x1b) - s_p1b;
        rr_printf("RRE1 elapsed=%u p00=%u p05=%u p15=%u p1b=%u busy_pct=%u\n",
                  el, p00, p05, p15, p1b, el ? (unsigned)(p00 * 100u / el) : 0u);
    }
    {   extern int foe_busy_mismatch(void);
        extern uint32_t g_c_slotscan;
        rr_printf("RRBZ bitmap_bad=%d slotscan_total=%u\n",
                  foe_busy_mismatch(), (unsigned)g_c_slotscan);
    }
    {   extern int foe_freelist_bad(void);
        rr_printf("RRFL free_bad=%d\n", foe_freelist_bad());
    }
}
uint64_t rr_bench_hash(void) { return s_hash; }
