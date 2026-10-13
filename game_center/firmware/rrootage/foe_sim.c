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

uint32_t g_foe_t_bml, g_foe_t_mv;
/* create 路径的分层计时（2026-09-26）：RRBY 已经证明最差步的 bml 时间里 96%
 * 落在 bml_run_sub（VM 派发 + 命令执行），而这一步里 create=68、scan=61376。
 * 所以要把「扫空槽」与「拷 Foe + 建 VM」分开量，而不是再靠相关去猜。
 *   t_scan  — foe_get_next() 里的倒序线性扫（每个槽一次 foe_live_flag 读）
 *   t_spawn — add_foe_normal/add_foe_active 整段（含上面的 t_scan）
 * 口径同 FOE_PROF_TICK()：宿主下恒 0。 */
uint32_t g_foe_t_scan, g_foe_n_scan, g_foe_t_spawn, g_foe_n_spawn;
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
    {   extern int qscr_compile_program(const BmlParser*, uint32_t);
        qscr_compile_program(&g_parsers[idx], (uint32_t)idx);
    }
    g_barrage_count++;
    return idx;
}
#else
/* aligned(8)：children/fpool 的指针算术假定 blob 4/8 对齐。g_blob 是 uint8_t
 * 数组（默认对齐 1），曾因 bss 布局变动落在 %4==2 的位置 → children 读取
 * misaligned trap（mtval=0x02029516 现场）。2026-09-26 (二十一) */
static uint8_t g_blob[MAX_BARRAGE][BARRAGE_BLOB_MAX] __attribute__((aligned(8)));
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
/* FOE_TRACE 诊断开关，结果缓存——热路径（越界/限位移除）原来每次都 getenv
 * 扫环境字符串，弹幕密集时每步几十次纯属白花。 */
static int foe_trace_on(void)
{
    static int cached = -1;
    if (cached < 0) cached = getenv("FOE_TRACE") ? 1 : 0;
    return cached;
}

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
int g_foe_pipe = 2; /* 默认 2 = FEP2 硬件搬移（保留，2026-09-29）。
                 * 满池实测 pipe2 13fps vs pipe0 14fps —— 差 1 帧，根因**不在搬移**
                 * 而在两边共同付出的代价：Foe 记录 224B、D-cache 4KB 单路，每活弹
                 * 热点跨 ~4 条 cache line 且相邻弹不共享 → 每弹 ~4 次 miss ≈ 400 拍。
                 * 两个循环每帧都扫同样 3072 槽：rb 4.9µs/槽 vs mv 4.4µs/槽，都是
                 * 被这个 miss 主导。FEP2 省掉的是**本来就被访存延迟盖住的算术**
                 * （免费），换来的是 5 次平面读（不免费）→ 净亏 1.4ms。
                 * 真正的刀 = 把每步热状态压成连续紧凑表（hot/cold 拆分，BmlImpl 同法）。
                 * 首步自检失败/页超时自动回落 pipe0。'x' 键切换诊断。 */
#ifndef REG
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#endif
#define FPIPE(o) REG(0xF8100500u+(o))
/* FEP2（P2）：g_foe_pipe==2 时弹的热态权威在 DDR 平面表（SoA，7×1024×4B）。
 * CPU 增量喂 mx/my + valid；硬件每组 4 条算完经 AXI 写回 x/y/flg 平面
 * （2026-09-29，取代 APB 逐字回读），CPU 每页 busy 落下后 sync_cache 直读。
 * 平面布局与 rtl/foe_pipe_axi.v 严格一致：x/y/mx/my/flg/px/py（px/py 平面
 * 仅为布局兼容保留，px/py 实取 Foe 结构体上一拍同步值）。flg: bit0=valid
 * bit1=xrev bit2=hw_hit。tbl_base 必须 16B 对齐（SoC 写端口不认窄传输）。 */
#define FEP2(o) REG(0xF8100700u+(o))
static uint32_t* fp2_tbl;
#define FP2_PLANE 1024u
#define FP2_FLG_VALID 1u
#define FP2_FLG_XREV  2u
#define FP2_FLG_HIT   4u
static uint8_t fp2_dirty[FOE_MAX];
static inline void foe_pipe_touch(const Foe* fe)
{
    if (g_foe_pipe == 2 && fp2_tbl) fp2_dirty[foe_index_of(fe)] = 1;
}
static int foe_pipe_flush(int nf);
/* 原版 foe.cc 的半速慢动作机制（存活弹 >processSpeedDownBulletsNum 时
 * interval 16→32，逻辑步率与玩家操控频率一起减半）已于 2026-09-28 按用户
 * 要求整体删除：nowait / interval / processSpeedDownBulletsNum 三个变量
 * 一并移除，逻辑步长恒 16 ms。防掉帧螺旋改由 rr_loop 的"每显示帧最多
 * 1 逻辑步"钳制承担（详见该处注释；2026-09-26"满池 35 ms 跑不动"的实测
 * 是 QSC1 上板前的数据，QSC1 后满池单步 bml 已降到 ~3 ms 量级）。 */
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
/* P0（2026-09-28）空闲链表：近满池（~1000/1024）时位图也要扫 ~31 个满字，
 * 仍是 O(n)（实测 slotscan 中位 6123/步）。栈式空闲链表 O(1)。不变量：
 * 每槽 alive→NOT_EXIST 恰压栈一次（foe_mark 是 spc 唯一写出口）、分配恰弹栈
 * 一次、foe_init 重建全栈。模式 2 = freelist（新默认），1 = 位图、0 = 原扫，
 * 保留作 'h' 键 A/B 对照。 */
static int16_t g_free_stk[FOE_MAX];
static int g_free_n;
/* RRQ（2026-09-28）：QSC1 事件分项计数/耗时（ticks）。 */
uint32_t g_q_n_fire, g_q_t_fire, g_q_n_chg, g_q_t_chg, g_q_n_impl, g_q_n_foe;
/* P1a（2026-09-28）紧凑弹绘制列表：协议见 foe_sim.h，构建在 foe_move_all 末尾。
 * 实体在 foe_pools_init 里进 DDR arena。 */
static RrDrawEnt* g_draw_list;
static int g_draw_n;
static int g_draw_dirty;
uint32_t g_foe_t_list;
uint32_t g_foe_t_poll, g_foe_t_rb, g_foe_t_all;   /* 临时剖析：FEP2 poll / CPU 读回 / foe_move_all 总 */
/* 与 frame_sim 的 RR_WORLD_POS 保持同式同分支（board 乘预倒数、host 除法，
 * 宿主命令哈希才不会漂）。 */
#ifdef RR_BOARD
#define RR_WORLD_POS_LOC(v) ((float)(v) * 0.0001f)
#else
#define RR_WORLD_POS_LOC(v) ((float)(v) / FIELD_SCREEN_RATIO)
#endif
void foe_pools_init(void)
{
    foes        = (Foe*)rr_arena_alloc(sizeof(Foe) * FOE_MAX, 8);
    g_runner_p  = (BmlRunner*)rr_arena_alloc(sizeof(BmlRunner) * FOE_MAX, 8);
    g_cmd_p     = (Cmd*)rr_arena_alloc(sizeof(Cmd) * FOE_MAX, 8);
    g_cmd_used_p= (uint8_t*)rr_arena_alloc((uint32_t)FOE_MAX, 8);
    g_draw_list = (RrDrawEnt*)rr_arena_alloc(sizeof(RrDrawEnt) * FOE_MAX, 8);
    /* 64B 对齐：硬件写回是 16B 单拍 AXI 写，tbl_base 低 4 位必须为 0 */
    fp2_tbl = (uint32_t*)rr_arena_alloc(7u*FP2_PLANE*4u, 64);
    if (fp2_tbl) memset(fp2_tbl, 0, 7u*FP2_PLANE*4u);
    {   /* QSCR 上下文（含每弹真 VM 状态 ~552 B）→ DDR（OCR bss 仅 12 KB） */
        extern void qscr_ctx_alloc(void*);
        void* qmem = rr_arena_alloc(560u * 1024u, 8);
        if (qmem) { memset(qmem, 0, 560u * 1024u); qscr_ctx_alloc(qmem); }
    }
    if (!foes || !g_runner_p || !g_cmd_p || !g_cmd_used_p || !g_draw_list) rr_printf("[rr] DDR arena full!\n");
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
/* 位图影子（2026-09-26）。RRBY 直接量出：最差步的 bml 里 act_us=22817，其中
 * scan_us=16370 —— 也就是 72% 花在 foe_get_next 的倒序扫槽上（73 次创建 × ~986
 * 槽，0.227 us/槽 ≈ 4 KiB 单路 D-cache 一次 miss）。改成 32 槽/次载入的位图后，
 * 一次创建只需 ~28 次字载入。选择顺序与 scanned 计数与原实现逐位一致，只由
 * foe_mark()/foe_init() 维护；读方仍一律读 foe_live_flag（顺序访问友好）。 */
#define FOE_BUSY_WORDS ((FOE_MAX + 31) / 32)
static uint32_t foe_busy[FOE_BUSY_WORDS];
/* mx/my 计算——SW 移动循环与 FEP2 spawn 喂表共用，逐位同式 */
static inline void foe_calc_mv(const Foe* fe, int* mx, int* my)
{
    int mx0 = (sctbl_get(fe->d) * fe->spd) >> 8;
    int my0 = -((sctbl_get(fe->d + 256) * fe->spd) >> 8);
    if (fe->speedRank == FIX_ONE) { *mx = mx0 + fe->vx; *my = my0 + fe->vy; }
    else if (fe->speedRank == 0) { *mx = 0; *my = 0; }
    else {
        fix_t mxq = (fix_t)(mx0 + fe->vx) * fe->speedRank;
        fix_t myq = (fix_t)(my0 + fe->vy) * fe->speedRank;
        *mx = (int)(mxq / FIX_ONE); *my = (int)(myq / FIX_ONE);
    }
}
static inline void foe_mark(Foe* fe, int v)
{
    int idx = foe_index_of(fe);
    int was = foe_live_flag[idx];
    fe->spc = v;
    foe_live_flag[idx] = (uint8_t)(v != NOT_EXIST);
    if (v != NOT_EXIST) foe_busy[idx >> 5] |=  (uint32_t)1u << (idx & 31);
    else {
        foe_busy[idx >> 5] &= ~((uint32_t)1u << (idx & 31));
        if (was && g_free_n < FOE_MAX) g_free_stk[g_free_n++] = (int16_t)idx;
    }
    if (g_foe_pipe == 2 && fp2_tbl) {
        uint32_t* P = fp2_tbl;
        if (v != NOT_EXIST && !was) {
            int mx, my; foe_calc_mv(fe, &mx, &my);
            mx = mx * fe->xReverse;
            P[idx]               = (uint32_t)fe->x;
            P[FP2_PLANE + idx]   = (uint32_t)fe->y;
            P[2*FP2_PLANE + idx] = (uint32_t)mx;
            P[3*FP2_PLANE + idx] = (uint32_t)my;
            P[4*FP2_PLANE + idx] = FP2_FLG_VALID | (fe->xReverse ? FP2_FLG_XREV : 0u);
            P[5*FP2_PLANE + idx] = (uint32_t)fe->x;
            P[6*FP2_PLANE + idx] = (uint32_t)fe->y;
            fp2_dirty[idx] = 0;
        } else if (v == NOT_EXIST && was) {
            P[4*FP2_PLANE + idx] &= ~FP2_FLG_VALID;
        }
    }
}
extern uint32_t g_c_create, g_c_slotscan;
/* 建弹拆解：一次上板量完 DMA 决策需要的全部数据。三条腿分别是找位/抄状态/建 VM。 */
uint32_t g_sp_t_alloc, g_sp_t_copy, g_sp_t_vminit, g_sp_n_morph, g_sp_n_simple, g_sp_children;

void foe_init(void)
{
    int i;
    /* spc 的清理分两条路：首次调用必须**全量**写 —— Foe 池在 DDR 竞技场，上电内容
     * 是垃圾，而 foe_live_flag（bss）全 0，只清"活槽"会漏掉这批垃圾。之后维持
     * 不变量 "foe_live_flag[i]==0 ⟹ foes[i].spc==NOT_EXIST"（foe_mark 是 spc 唯一
     * 出口）就只需清活槽：换关时活弹只有几十个，而非 1024 个。
     * 为什么在意：这条循环按 sizeof(Foe)≈224B 步长散写，1024 次全不命中 D-cache，
     * 实测是换关瞬间 ~1ms 的 DDR 突发 —— 它把扫描输出的行预取（8 bank /
     * LOOKAHEAD=7，约 233us 余量）饿死，扫描输出对没准备好的行输出 24'hff00ff
     * 占位色，就是用户看到的"移动摇杆瞬间一条横穿整个显示屏的粉色长条"。
     * （2026-09-29 定位，见 HANDOFF 六十。） */
    static int pool_primed;
    if (!pool_primed) {
        pool_primed = 1;
        for (i = 0; i < FOE_MAX; i++) foes[i].spc = NOT_EXIST;
    } else {
        for (i = 0; i < FOE_MAX; i++) if (foe_live_flag[i]) foes[i].spc = NOT_EXIST;
    }
    for (i = 0; i < FOE_MAX; i++) {
        foe_live_flag[i] = 0; g_cmd_used[i] = 0;
        {   extern void qscr_ctx_clear(uint32_t);
            qscr_ctx_clear((uint32_t)i); }
    }
    for (i = 0; i < FOE_BUSY_WORDS; i++) foe_busy[i] = 0u;
    for (i = 0; i < FOE_MAX; i++) g_free_stk[i] = (int16_t)i;
    g_free_n = FOE_MAX;
    g_draw_n = 0;
    g_draw_dirty = 1;
    foeIdx = FOE_MAX;
}

/* Backwards rotating search for the first free slot, over the 32-slot bitmap.
 *
 * 原实现是「逐槽读 foe_live_flag[]」的倒序轮转线性扫：池子近满时每次创建要走
 * ~900 槽，实测 0.227 us/槽（RRBY s1: scan_us=16370、n_scan=73、g_c_slotscan=72009）。
 * 2026-09-26 的旧结论「换位图只值 6%」是用**跨步相关**推的，本轮用 RRBY 直接计时
 * 推翻了它：这笔钱就花在这个循环里。
 *
 * 本实现按 word 倒序推进（每字 32 槽），只在命中的字里按位找，且
 *   - 选择顺序与原实现完全相同（从 foeIdx-1 起倒序、回绕、取第一个空槽）；
 *   - scanned 计数与原实现完全相同（跳过的整字槽位也逐槽计入）；
 *   - 池满时与原实现一样返回 NULL，且 foeIdx 回到调用前的值。
 * 所以行为（含槽位分配顺序）逐位不变。 */
int g_foe_alloc_bm = 2;   /* 'h' 键：2 = 空闲链表（P0，默认），1 = 位图，0 = 原逐槽字节扫 */

Foe* foe_get_next(void)
{
    const int start = foeIdx;                        /* 全满时原实现会回到这个值 */
    int scanned = 0, found = -1;
    uint32_t t0 = FOE_PROF_TICK();
    if (!g_foe_alloc_bm) {
        /* 原实现，保留作同启动 A/B 的对照臂。 */
        int i;
        for (i = 0; i < FOE_MAX; i++) {
            foeIdx--; if (foeIdx < 0) foeIdx = FOE_MAX - 1;
            scanned++;
            if (!foe_live_flag[foeIdx]) { found = foeIdx; break; }
        }
        if (found < 0) foeIdx = start;
    } else if (g_foe_alloc_bm == 2) {
        /* P0：空闲链表（LIFO），O(1)。上电默认走这条（g_foe_alloc_bm=2）。 */
        scanned = 1;
        found = (g_free_n > 0) ? g_free_stk[--g_free_n] : -1;
        if (found >= 0) foeIdx = found;
    } else {
        const int NW = FOE_BUSY_WORDS;
        int first = (start - 1 + FOE_MAX) % FOE_MAX;
        int w = first >> 5, bit = first & 31, k, b;
        for (k = 0; k < NW; k++) {
            uint32_t m = foe_busy[w];
            if (m != 0xFFFFFFFFu) {
                for (b = bit; b >= 0; b--) {
                    scanned++;
                    if (!((m >> b) & 1u)) { found = (w << 5) + b; break; }
                }
                if (found >= 0) break;
            } else {
                scanned += bit + 1;                  /* 整字占用：一次载入跳 32 槽 */
            }
            w = (w - 1 + NW) % NW;
            bit = 31;
        }
        foeIdx = (found >= 0) ? found : start;
    }
    g_foe_t_scan += FOE_PROF_TICK() - t0;
    g_foe_n_scan++;
    g_c_slotscan += (uint32_t)scanned;   /* one add per call, not per slot */
    if (found < 0) return NULL;
    return &foes[found];
}

/* 自证不变量：位图影子必须与 foe_live_flag[] 逐槽一致（rr_bench 报告时调用）。 */
int foe_busy_mismatch(void)
{
    int i, n = 0;
    for (i = 0; i < FOE_MAX; i++) {
        int bit = (int)((foe_busy[i >> 5] >> (i & 31)) & 1u);
        if (bit != (foe_live_flag[i] ? 1 : 0)) n++;
    }
    return n;
}

void foe_remove_forced(Foe* fe)
{
    int fi = foe_index_of(fe);
    extern void qscr_ctx_clear(uint32_t);
    foe_mark(fe, NOT_EXIST);
    g_cmd_used[fi] = 0;
    qscr_ctx_clear((uint32_t)fi);   /* QSCR 上下文同步清（否则槽复用后双重驱动） */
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
    g_sp_children += (uint32_t)c->count;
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
    return (fix_t)(((rr_wide)rand_msvc() * FIX_ONE) / RAND_MAX);
}
static int cb_turn(BmlRunner* r) { (void)r; return g_last_tick; }

static void add_foe_normal(Foe* parent, int d, int spd, int color);
/* QSCR 建弹入口：返回**新建的弹**（parent 是发射源；add_foe_normal_inner
 * 内部自行 foe_get_next 分配。QSCR 曾把预取槽当 parent 传 → 垃圾弹崩溃）。 */
Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color);
static Foe* g_last_spawned;
static void add_foe_active(Foe* parent, int d, int spd, int color, const BmlState* st);
static void add_foe_normal_inner(Foe* parent, int d, int spd, int color);
static void add_foe_active_inner(Foe* parent, int d, int spd, int color, const BmlState* st);

/* ---- 重放轨迹记录（事件时间线地基，2026-09-26 (二十四)）----
 * 每次 create 记录 (逻辑步序, x, y, dir, spd) 的 FNV 流式哈希；
 * rr_bench_start 把上一轮哈希存 prev，两轮 det 调度下逐位一致 = 弹幕轨迹
 * 可确定性重放 —— 事件时间线（预展开查表建弹）的前提。 */
uint64_t g_replay_hash;
uint32_t g_replay_n;
static void rr_replay_rec(int32_t x, int32_t y, fix_t d, fix_t s)
{
    extern int g_bml_turn;
    uint32_t w[6];
    w[0] = (uint32_t)g_bml_turn;
    w[1] = (uint32_t)x; w[2] = (uint32_t)y;
    w[3] = (uint32_t)d; w[4] = (uint32_t)s;
    w[5] = 0u;
    for (int _i = 0; _i < 6; _i++) {
        g_replay_hash = (g_replay_hash ^ w[_i]) * 1099511628211ULL;
    }
    g_replay_n++;
}
void rr_replay_reset(void) { g_replay_hash = 1469598103934665603ULL; g_replay_n = 0; }

static void cb_create_simple(BmlRunner* r, fix_t direction, fix_t speed)
{
    Foe* fe = (Foe*)r->user;
    add_foe_normal(fe, foe_deg_to_unit(direction), foe_spd_to_int(speed), fe->color + 1);
    fe->fireCnt++;
    rr_replay_rec(fe->x, fe->y, direction, speed);
}
static void cb_create_active(BmlRunner* r, const BmlState* st, fix_t direction, fix_t speed)
{
    Foe* fe = (Foe*)r->user;
    add_foe_active(fe, foe_deg_to_unit(direction), foe_spd_to_int(speed), fe->color + 1, st);
    fe->fireCnt++;
    rr_replay_rec(fe->x, fe->y, direction, speed);
}
static void cb_vanish(BmlRunner* r) { foe_remove_command((Foe*)r->user); }
static void cb_change_direction(BmlRunner* r, fix_t d) { Foe* fe_=(Foe*)r->user; fe_->d = foe_deg_to_unit_raw(d); foe_pipe_touch(fe_); }
static void cb_change_speed(BmlRunner* r, fix_t s) { Foe* fe_=(Foe*)r->user; fe_->spd = foe_spd_to_int(s); foe_pipe_touch(fe_); }
static void cb_accel_x(BmlRunner* r, fix_t ax)
{
    Foe* fe_ = (Foe*)r->user;
    fe_->vx = (int)(((rr_wide)ax * COMMAND_SCREEN_VEL_RATE) / FIX_ONE);
    foe_pipe_touch(fe_);
}
static void cb_accel_y(BmlRunner* r, fix_t ay)
{
    Foe* fe_ = (Foe*)r->user;
    fe_->vy = (int)(((rr_wide)ay * COMMAND_SCREEN_VEL_RATE) / FIX_ONE);
    foe_pipe_touch(fe_);
}
static fix_t cb_speed_x(BmlRunner* r)
{
    return (fix_t)(((rr_wide)((Foe*)r->user)->vx * FIX_ONE) / COMMAND_SCREEN_VEL_RATE);
}
static fix_t cb_speed_y(BmlRunner* r)
{
    return (fix_t)(((rr_wide)((Foe*)r->user)->vy * FIX_ONE) / COMMAND_SCREEN_VEL_RATE);
}

/* 第二期接入的前置声明（定义在文件后部）。
 * **默认 1 = FPGA 执行**（实测 bml −52%、最差帧 −64%）；'0' 键可切回 CPU 对照。
 * 注意：当前两臂弹数仍差 6.5%（行为未完全等价，收尾中）。 */
int g_use_qsc1 = 1;
static void qsc1_cb_fire(void* ctx, uint32_t fire_node);
static void qsc1_cb_change(void* ctx, uint32_t node, uint32_t kind);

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

/* Active appearance must track shapeType (draw reads bshape/bsize, not the
   cold arrays). Same numbers as morphBullet*[shapeType] — bit-identical. */
static inline void foe_sync_appearance(Foe* fe)
{
    int t = fe->shapeType;
    if (t < 0) t = 0;
    if (t >= BULLET_TYPE_NUM) t = BULLET_TYPE_NUM - 1;
    fe->bshape = fe->morphBulletShape[t];
    fe->bsize = fe->morphBulletSize[t];
    /* 防御：boss 的弹外观由 randN 随机生成（boss_sim.c:314），换格重建时若某
     * 字段残留/未初始化，bsize 会是异常值 → 渲染画出粉色长条（用户报告：选关
     * 界面移动摇杆换格时随机出现）。正常 baseSize 是 Q(0.3..0.4) × (224..328)/256
     * ≈ FIX_ONE 的 26%..51%，故 [1%, 100%] 之外一律钳回默认 —— 只拦垃圾值。
     * bshape（图块族 0..6，atlas 只有 t0..t6）同理不设防会把 op7 引到错误图块
     * —— 也钳回 0。bsize 钳制上板后长条仍现 → 垃圾源不止 bsize 一处。 */
    /* 侦察哨：钳制 firing 说明垃圾源仍在——先抓原始值再钳，报到 UART（限 30 条）。
     * 若用户仍见长条而此哨沉默 → 垃圾在 draw 侧才出现（frame_sim drawBullets 有第二哨）。
     * 上限 0.55：合法 bsize 最大 = base Q(0.4)×IKA(256+71)/256 ≈ 0.511（普通模式
     * ≤0.50），0.55 只拦垃圾；旧上限 1.0 会放行 0.5~1.0 区间的垃圾（scale 1.4~2.8，
     * 恰好能画出"长条"却两哨都不响——2026-09-28 收紧）。 */
    {
        static unsigned g_appear_fix;
        fix_t raw_bsize = fe->bsize;
        int raw_bshape = fe->bshape, fired = 0;
        if (fe->bsize <= FIX_ONE / 100 || fe->bsize > FIX_ONE * 55 / 100) { fe->bsize = FIX_ONE / 3; fired = 1; }
        if (fe->bshape < 0 || fe->bshape > 6) { fe->bshape = 0; fired = 1; }
        if (fired && g_appear_fix < 30) {
            g_appear_fix++;
            rr_printf("[rr] appear-fix#%u raw_bsize=%llx raw_bshape=%d st=%d idx=%d\n",
                      g_appear_fix, (unsigned long long)raw_bsize,
                      raw_bshape, (int)fe->shapeType, (int)(fe - foes));
        }
    }
    /* same expression as frame_sim qd_of — must stay in lockstep for bit-identity */
    fe->bsize_f = (float)fe->bsize * (1.0f / 281474976710656.0f);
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

/* create 计时包装：把「扫槽 + 拷 Foe + 建 VM」整段算进 t_spawn（含 t_scan）。
 * 内层函数保持原样，行为零改动。 */
static void add_foe_normal(Foe* parent, int d, int spd, int color)
{
    uint32_t t0 = FOE_PROF_TICK();
    add_foe_normal_inner(parent, d, spd, color);
    g_foe_t_spawn += FOE_PROF_TICK() - t0;
    g_foe_n_spawn++;
}

static void add_foe_normal_inner(Foe* parent, int d, int spd, int color)
{
    Foe* fe;
    int idx;
    g_c_create++;
    if (parent->limiter && parent->limiter->on && parent->spc == BATTERY) return;
    if (parent->morphCnt > 0 && (!parent->morphHalf || (parent->fireCnt & 1))) {
        const BmlParser* mp;
        {   uint32_t ta = FOE_PROF_TICK();
            fe = foe_get_next();
            g_sp_t_alloc += FOE_PROF_TICK() - ta;
            if (!fe) return;
            g_last_spawned = fe;
            ta = FOE_PROF_TICK();
            copy_spawn(fe, parent, d, spd, color);
            g_sp_t_copy += FOE_PROF_TICK() - ta;
        }
        g_sp_n_morph++;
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
        {   uint32_t tv = FOE_PROF_TICK();
            runner_setup(idx);
            cmd_init_top(&g_cmd[idx], idx, mp);
            g_sp_t_vminit += FOE_PROF_TICK() - tv;
        }
        g_cmd_used[idx] = 1;
        foe_mark(fe, ACTIVE_BULLET);
        fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
        foe_sync_appearance(fe);
        if (fe->limiter) fe->limiter->cnt++;
        return;
    }
    {   uint32_t ta = FOE_PROF_TICK();
        fe = foe_get_next();
        g_sp_t_alloc += FOE_PROF_TICK() - ta;
        if (!fe) return;
        g_last_spawned = fe;
        ta = FOE_PROF_TICK();
        copy_spawn(fe, parent, d, spd, color);
        g_sp_t_copy += FOE_PROF_TICK() - ta;
    }
    g_sp_n_simple++;
    idx = foe_index_of(fe);
    g_cmd_used[idx] = 0;
    foe_mark(fe, BULLET);
    if (fe->limiter) fe->limiter->cnt++;
}

static void add_foe_active(Foe* parent, int d, int spd, int color, const BmlState* st)
{
    uint32_t t0 = FOE_PROF_TICK();
    add_foe_active_inner(parent, d, spd, color, st);
    g_foe_t_spawn += FOE_PROF_TICK() - t0;
    g_foe_n_spawn++;
}

static void add_foe_active_inner(Foe* parent, int d, int spd, int color, const BmlState* st)
{
    Foe* fe;
    g_c_create++;
    fe = foe_get_next();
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
        {   extern int g_use_qscr; extern int qscr_ctx_init(uint32_t, uint32_t);
            extern uint8_t g_qscr_ok[160];
            if (g_use_qscr && barrage < 160 && g_qscr_ok[barrage]) {
                runner_setup(idx);                 /* QSCR 也要 runner vtable */
                qscr_ctx_init((uint32_t)idx, (uint32_t)barrage);
                foe_mark(fe, BATTERY);
                return fe;
            }
        }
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
    uint32_t t_all0 = FOE_PROF_TICK();
    /* FEP2（g_foe_pipe==2）：数据面 = DDR 平面表（SoA）。CPU 只喂 mx/my/valid
     * 增量；硬件每组 4 条算完经 AXI 写回 x/y/flg 平面（2026-09-29，取代 APB
     * 逐字回读——字段/库/游标三重映射整类消失，HANDOFF 五十六）。每页 busy
     * 落下即写回全部落盘（硬件逐笔等 B 响应），sync_cache 失效 CPU 旧行后直读。
     * 本段先于 bml 步进：发弹位置必须用本步移动后的坐标。 */
    if (g_foe_pipe == 2 && fp2_tbl) {
        {   /* 隔离自检（一次性，先于一切真实数据落表）：nrec=4、船放远、界放宽，
             * 4 条记录 lane 各异（x 步进 10、y 步进 100、mx=k+1、my=9），处理完
             * 逐条对照写回平面。失败/超时即回落 pipe0（本步起软件搬移，不冻局）。
             * 自检会改写 0..3 槽平面与 ship/bound/nrec —— 回填与每步配置随后恢复。 */
            static int selftest_done;
            if (!selftest_done) {
                uint32_t* P = fp2_tbl;
                int k, bad = 0;
                selftest_done = 1;
                for (k = 0; k < 4; k++) {
                    P[k]               = (uint32_t)(1000 + k * 10);
                    P[FP2_PLANE + k]   = (uint32_t)(2000 + k * 100);
                    P[2*FP2_PLANE + k] = (uint32_t)(k + 1);
                    P[3*FP2_PLANE + k] = 9u;
                    P[4*FP2_PLANE + k] = FP2_FLG_VALID;
                }
                { extern void sync_cache(void); sync_cache(); }
                /* 启动前回读：确认 CPU 的写真的落进了 DDR（劈开"CPU 写没落"
                 * 与"硬件 16B 写回截断"两种可能 —— 2026-09-29 记录 1-3 读回
                 * 全 0 时需要这个分界）。 */
                rr_printf("[fep2t] pre x=%d,%d,%d,%d y0=%d f=%x,%x,%x,%x\n",
                          (int)P[0], (int)P[1], (int)P[2], (int)P[3],
                          (int)P[FP2_PLANE],
                          (unsigned)P[4*FP2_PLANE], (unsigned)P[4*FP2_PLANE + 1],
                          (unsigned)P[4*FP2_PLANE + 2], (unsigned)P[4*FP2_PLANE + 3]);
                FEP2(0x08) = 0x40000000u; FEP2(0x0c) = 0x40000000u; /* 船放远：无 hit */
                FEP2(0x10) = 8000u;
                FEP2(0x14) = 0x7fffffffu; FEP2(0x18) = 0x7fffffffu; /* 界放宽：无 oob */
                FEP2(0x1c) = 4u;                                    /* 只处理 4 条 */
                FEP2(0x20) = (uint32_t)(uintptr_t)fp2_tbl;
                FEP2(0x04) = 1;
                { uint32_t guard; for (guard = 0; guard < 2000000u && !(FEP2(0x20) & 1u); guard++) { } }
                if (!(FEP2(0x20) & 1u)) { bad = 1; rr_printf("[fep2t] TIMEOUT\n"); }
                else {
                    { extern void sync_cache(void); sync_cache(); }
                    for (k = 0; k < 4; k++) {
                        if (P[k]               != (uint32_t)(1000 + k * 10 + k + 1)) bad = 1;
                        if (P[FP2_PLANE + k]   != (uint32_t)(2000 + k * 100 + 9))   bad = 1;
                        if (P[4*FP2_PLANE + k] != FP2_FLG_VALID)                    bad = 1;
                    }
                }
                FEP2(0x1c) = 256u;   /* 恢复每页记录数（自检改成 4） */
                rr_printf("[fep2t] %s x=%08x,%08x,%08x,%08x y=%08x,%08x,%08x,%08x\n",
                          bad ? "FAIL" : "pass",
                          (unsigned)P[0], (unsigned)P[1], (unsigned)P[2], (unsigned)P[3],
                          (unsigned)P[FP2_PLANE], (unsigned)P[FP2_PLANE + 1],
                          (unsigned)P[FP2_PLANE + 2], (unsigned)P[FP2_PLANE + 3]);
                rr_printf("[fep2t]    mx=%08x,%08x,%08x,%08x my=%08x,%08x,%08x,%08x f=%x,%x,%x,%x\n",
                          (unsigned)P[2*FP2_PLANE], (unsigned)P[2*FP2_PLANE + 1],
                          (unsigned)P[2*FP2_PLANE + 2], (unsigned)P[2*FP2_PLANE + 3],
                          (unsigned)P[3*FP2_PLANE], (unsigned)P[3*FP2_PLANE + 1],
                          (unsigned)P[3*FP2_PLANE + 2], (unsigned)P[3*FP2_PLANE + 3],
                          (unsigned)P[4*FP2_PLANE], (unsigned)P[4*FP2_PLANE + 1],
                          (unsigned)P[4*FP2_PLANE + 2], (unsigned)P[4*FP2_PLANE + 3]);
                rr_printf("[fep2t] 期望 x=3e9,3f4,3ff,40a y=7d9,83d,8a1,905 mx=1,2,3,4 my=9,9,9,9 f=1,1,1,1\n");
                if (bad) { g_foe_pipe = 0; rr_printf("[fep2t] -> fallback pipe0\n"); }
            }
        }
        if (g_foe_pipe == 2) {
        int pg;
        /* 模式切换回填：中途从 pipe0/1 切到 pipe2 时，已存活弹的平面可能与结构体
         * 不同步，检测到切换即全量回填。首次进入（last_pipe=-1）也回填一次，
         * 顺带覆盖自检改写过的 0..3 槽。写回方案下平面即唯一真值，
         * 启动路径不再有"回读垃圾清池"一类 bug。 */
        {   static int last_pipe = -1;
            if (last_pipe != g_foe_pipe) {
                last_pipe = g_foe_pipe;
                for (i = 0; i < FOE_MAX; i++) if (foe_live_flag[i]) {
                    uint32_t* P = fp2_tbl;
                    int mx, my;
                    foe_calc_mv(&foes[i], &mx, &my);
                    mx = mx * foes[i].xReverse;
                    P[i] = (uint32_t)foes[i].x;
                    P[FP2_PLANE + i] = (uint32_t)foes[i].y;
                    P[2*FP2_PLANE + i] = (uint32_t)mx;
                    P[3*FP2_PLANE + i] = (uint32_t)my;
                    P[4*FP2_PLANE + i] = FP2_FLG_VALID |
                        (foes[i].xReverse ? FP2_FLG_XREV : 0u);
                }
            }
        }
        for (i = 0; i < FOE_MAX; i++) if (fp2_dirty[i]) {
            uint32_t* P = fp2_tbl;
            int mx, my; foe_calc_mv(&foes[i], &mx, &my);
            mx = mx * foes[i].xReverse;
            P[2*FP2_PLANE + i] = (uint32_t)mx;
            P[3*FP2_PLANE + i] = (uint32_t)my;
            fp2_dirty[i] = 0;
        }
        { extern void sync_cache(void); sync_cache(); }   /* 平面对硬件可见 */
        FEP2(0x08) = (uint32_t)ship.x;
        FEP2(0x0c) = (uint32_t)ship.y;
        FEP2(0x10) = 8000u;                                /* AABB 早拒半径 */
        FEP2(0x14) = (uint32_t)(FIELD_WIDTH_8 / 2);
        FEP2(0x18) = (uint32_t)(FIELD_HEIGHT_8 / 2);
        /* 4 页 × 256 记录；tbl_base = 页内 x 平面字节地址（16B 对齐，alloc(…,64)） */
        for (pg = 0; pg < 4 && g_foe_pipe == 2; pg++) {
            uint32_t t_p0 = FOE_PROF_TICK();
            FEP2(0x20) = (uint32_t)(uintptr_t)fp2_tbl + (uint32_t)pg * 1024u;
            FEP2(0x04) = 1;                                /* start */
            {   /* busy 落下 = 本页装载+处理+写回全部完成（写回逐笔等 B 响应） */
                uint32_t guard;
                for (guard = 0; guard < 2000000u && !(FEP2(0x20) & 1u); guard++) { }
                if (!(FEP2(0x20) & 1u)) {
                    rr_printf("[fep2] page %d TIMEOUT -> pipe0\n", pg);
                    g_foe_pipe = 0;
                    break;
                }
            }
            g_foe_t_poll += FOE_PROF_TICK() - t_p0;        /* 等硬件（含 APB 轮询） */
            { extern void sync_cache(void); sync_cache(); }/* 失效 CPU 旧行再读硬件新值 */
            uint32_t t_r0 = FOE_PROF_TICK();
            /* 结果直读平面：px/py = 旧位置取结构体（写回后平面已是"新"值，
             * 与软件臂 fe->px=fe->x 逐位同义）；x/y/flg = 硬件写回；
             * oob 移除 + slowMv + hit 副作用与软件臂同口径 */
            /* 分块读（2026-09-29 根因修复）：D-cache 4KB 单路，而平面间距
             * FP2_PLANE=1024 字 = 4096B **恰等于 cache 大小** → 5 个平面全部
             * 映射到同一 set，逐弹交错读时每弹 5 次必然 miss 且无法复用
             * （3072 弹/帧 × 5 × ~100 拍 ≈ 15ms，与实测 rb 吻合）。
             * 按 16 弹（=64B = 1 条线；i%16==0 时 64B 对齐）成块读：每平面每块
             * 只 1 次 miss，5 次/16 弹 → 理论 16× 降幅。 */
            for (i = pg * 256; i < (pg + 1) * 256; i += 16) {
                int32_t bx[16], by[16], bmx[16], bmy[16], bfl[16];
                int k;
                for (k = 0; k < 16; k++) bx[k]  = (int32_t)fp2_tbl[i + k];
                for (k = 0; k < 16; k++) by[k]  = (int32_t)fp2_tbl[FP2_PLANE + i + k];
                for (k = 0; k < 16; k++) bmx[k] = (int32_t)fp2_tbl[2*FP2_PLANE + i + k];
                for (k = 0; k < 16; k++) bmy[k] = (int32_t)fp2_tbl[3*FP2_PLANE + i + k];
                for (k = 0; k < 16; k++) bfl[k] = (int32_t)fp2_tbl[4*FP2_PLANE + i + k];
                for (k = 0; k < 16; k++) {
                    int idx = i + k;
                    Foe* fe = &foes[idx];
                    int mx, my;
                    if (!foe_live_flag[idx]) continue;
                    fe->px = fe->x; fe->py = fe->y;
                    mx = (int)bmx[k]; my = (int)bmy[k];
                    fe->mx = mx; fe->my = my;
                    fe->x = (int)bx[k];
                    fe->y = (int)by[k];
                    { uint32_t fl = (uint32_t)bfl[k];
                      if (!(fl & FP2_FLG_VALID)) { foe_remove_forced(fe); continue; }  /* oob */
                      if ((fl & FP2_FLG_HIT) && g_foe_ship_hit && fe->spc != BATTERY &&
                          g_foe_ship_hit(fe)) { foe_remove_forced(fe); continue; }
                    }
                    if (fe->spc != BATTERY) {
                        int amx = mx < 0 ? -mx : mx, amy = my < 0 ? -my : my;
                        if (amx + amy < 64) { if (++fe->slowMvCnt > 60) { foe_remove_forced(fe); continue; } }
                        else fe->slowMvCnt = 0;
                    }
                }
            }
            g_foe_t_rb += FOE_PROF_TICK() - t_r0;          /* CPU 每弹读回循环 */
        }
        }
    }
    /* 旧 FEP1 弃用说明：bulk-copy 方案已由 FEP2（AXI 装载 + 结果写回平面）取代 */
    g_last_tick = tick;
    { extern int g_bml_turn; g_bml_turn = tick; }
    for (i = 0; i < FOE_MAX; i++) {
        Foe* fe = &foes[i];
        if (!foe_live_flag[i]) continue;
        {   /* QSCR 协处理器路径：ctx 弹/敌机每步一次顺序执行 */
            extern int g_use_qscr; extern int qscr_ctx_used(uint32_t);
            extern void qscr_step(uint32_t, Foe*, const BmlParser*, BmlRunner*, uint32_t, int);
            if (g_use_qscr && qscr_ctx_used((uint32_t)i)) {
                const BmlParser* qp = foe_barrage(fe->barrage);
                uint32_t t_b0 = FOE_PROF_TICK();
                if (qp) {
                    extern int qsc1_prog_hw(uint32_t);
                    if (g_use_qsc1 && qsc1_prog_hw(fe->barrage)) {
                        /* 第二期：FPGA 执行（CFU 单步 ~6 周期） */
                        extern int qsc1_run_step(uint32_t, const BmlParser*, BmlRunner*,
                                                 void*, void*, void*);
                        extern void qsc1_ensure_prog(uint32_t);
                        extern void qscr_ctx_get_pc(uint32_t, uint32_t*, int32_t*);
                        extern void qscr_ctx_set_pc(uint32_t, uint32_t, int32_t);
                        extern uint32_t qsc1_cpu_pc; extern int32_t qsc1_cpu_at;
                        uint32_t pc0; int32_t at0;
                        qsc1_ensure_prog(fe->barrage);
                        qscr_ctx_get_pc((uint32_t)i, &pc0, &at0);
                        qsc1_cpu_pc = pc0; qsc1_cpu_at = at0;
                        qsc1_run_step((uint32_t)g_bml_turn, qp, &g_runner[i],
                                      (void*)(uintptr_t)i, qsc1_cb_fire, qsc1_cb_change);
                        qscr_ctx_set_pc((uint32_t)i, qsc1_cpu_pc, qsc1_cpu_at);
                    } else {
                        qscr_step((uint32_t)i, fe, qp, &g_runner[i], fe->barrage,
                                  fe->spc == BATTERY);
                    }
                }
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
            }
        }
        if (g_cmd_used[i]) {
            Cmd* c = &g_cmd[i];
            int k;
            uint32_t t_b0 = FOE_PROF_TICK();
            if (c->count < 1 || c->count > CMD_MAX_IMPL) {
                fprintf(stderr, "[foe] BAD Cmd.count=%d idx=%d spc=%d tick=%d\n",
                        c->count, i, fe->spc, tick);
                g_cmd_used[i] = 0;
                {   extern void qscr_ctx_clear(uint32_t);
                    qscr_ctx_clear((uint32_t)i); }
                g_foe_t_bml += FOE_PROF_TICK() - t_b0;
                continue;
            }
            if (fe->spc == BATTERY && cmd_is_end(c)) {
                const BmlParser* p = foe_barrage(fe->barrage);
                if (p) cmd_init_top(c, i, p);
                /* foe.cc: IKA_ALTERNATE(_SHOT) 的电池换弹幕时翻色 */
                if (mode == IKA_MODE && (fe->ikaType == 1 || fe->ikaType == 3)) fe->color ^= 1;
            }
            g_q_n_foe++;
            g_q_n_impl += (uint32_t)c->count;
            for (k = 0; k < c->count; k++) bml_impl_run(&c->impls[k]);
            g_foe_t_bml += FOE_PROF_TICK() - t_b0;
#ifdef RR_WIDE_PROF
            { extern uint32_t g_t_vm; g_t_vm = g_foe_t_bml; } /* 同一口径，报告用 */
#endif
            if (fe->spc == NOT_EXIST_TMP) { foe_remove_forced(fe); continue; }
        if (fe->cntTotal < 8 /* LIMITER_VANISH_CNT */ &&
            (fe->spc == ACTIVE_BULLET || fe->spc == BULLET) &&
            fe->limiter && fe->limiter->on) {
            if (foe_trace_on())
                fprintf(stderr, "[foe] remove limiter idx=%d spc=%d\n", i, fe->spc);
            foe_remove_forced(fe);
            continue;
        }
        }

        if (g_foe_pipe == 2) { fe->cnt++; fe->cntTotal++; }  /* 旋转相位；移动归 FEP2 */
        if (g_foe_pipe != 2) {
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
            if (foe_trace_on())
                fprintf(stderr, "[foe] remove oob idx=%d spc=%d pos=(%d,%d)\n",
                        i, fe->spc, fe->px, fe->py);
            g_foe_t_mv += FOE_PROF_TICK() - t_m0;
            foe_remove_forced(fe);
            continue;
        }
        g_foe_t_mv += FOE_PROF_TICK() - t_m0;
        }
        nf++;
    }

    if (g_foe_pipe == 1) nf = foe_pipe_flush(0);
    /* 原 foe.cc 在此处按存活弹数拉长 interval（>600 弹半速慢动作），
     * 2026-09-28 按用户要求删除：逻辑步长恒 16 ms，不再有弹数门控。 */
    /* P1a：置脏即可——列表在渲染取用时尚构建（每显示帧恰 1 次）。早期版本
     * 在此逐构建，但 clamp 3 下每帧最多 3 步 = 3 次构建，实测逻辑段
     * 42→56ms（净亏）；弹记录在 move 循环后早已被逐出 cache，二次全量
     * 随机读太贵。 */
    g_draw_dirty = 1;
    g_foe_t_all += FOE_PROF_TICK() - t_all0;
    return nf;
}

/* P1a 消费端：render 每显示帧取一次，首次取用时构建（0~3 步的末态）。
 * 构建是 pass 二次遍历——move 循环已把记录逐出 cache，这里按顺序重读
 * （不可避免）；计 1 次/帧而非 3 次/步。 */
const RrDrawEnt* foe_draw_list(int* n_out)
{
    if (g_draw_dirty) {
        int n = 0;
        unsigned i2;
        for (i2 = 0; i2 < (unsigned)FOE_MAX; i2++) {
            Foe* fe = &foes[i2];
            RrDrawEnt* e;
            if (!foe_live_flag[i2] || fe->spc == BATTERY) continue;
            e = &g_draw_list[n++];
            e->sx = RR_WORLD_POS_LOC(fe->x);
            e->sy = -RR_WORLD_POS_LOC(fe->y);
            e->bsize_f = fe->bsize_f;
            {
                /* draw 侧第二哨：构建时钳（原始值上报，限 30 条） */
                float bs = e->bsize_f;
                if (!(bs >= 0.0f && bs <= 0.55f)) {
                    static unsigned g_draw_fix;
                    if (g_draw_fix < 30) {
                        g_draw_fix++;
                        rr_printf("[rr] draw-fix#%u bsize_f_x1000=%d bshape=%d spc=%d idx=%d\n",
                                  g_draw_fix, (int)(bs * 1000.0f), (int)fe->bshape,
                                  (int)fe->spc, (int)i2);
                    }
                    e->bsize_f = 0.36f;
                }
            }
            e->d = (uint16_t)(1023 - get_deg(fe->x - fe->px, fe->y - fe->py));
            e->cnt = (uint16_t)fe->cnt;
            e->bshape = (uint8_t)fe->bshape;
            e->color = (uint8_t)fe->color;
            e->pad = 0;
        }
        g_draw_n = n;
        g_draw_dirty = 0;
    }
    if (n_out) *n_out = g_draw_n;
    return g_draw_list;
}

/* P0 自证：栈占用必须恰等于死槽数，且栈内槽必须都死、无重复。
 * 重复压栈/漏压栈必然破坏其中一条（bench 报告调用，O(n)）。 */
int foe_freelist_bad(void)
{
    static uint8_t seen[FOE_MAX];
    int i, live = 0, k, bad = 0;
    for (i = 0; i < FOE_MAX; i++) live += foe_live_flag[i] ? 1 : 0;
    if (g_free_n != FOE_MAX - live) return 1;
    for (i = 0; i < FOE_MAX; i++) seen[i] = 0;
    for (k = 0; k < g_free_n; k++) {
        int idx = g_free_stk[k];
        if (idx < 0 || idx >= FOE_MAX || foe_live_flag[idx] || seen[idx]) bad++;
        else seen[idx] = 1;
    }
    return bad;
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

Foe* qscr_add_foe_normal(Foe* parent, int d, int spd, int color)
{
    g_last_spawned = 0;
    add_foe_normal(parent, d, spd, color);
    return g_last_spawned;
}

/* ================================================================
 * 第二期接入：QSC1 硬件执行（foe_move_all 分流）
 * 可走硬件的 QSCR 弹改调 qsc1_run_step；事件回调在此实现（能访问 foes/runner）。
 * ================================================================ */
/* g_use_qsc1 定义在前（前置声明处）；'0' 键切换 */

/* bml_vm.c 侧的第二期接口（QSC1 求值/上下文） */
extern void qscr_ctx_bind(uint32_t foe_idx, const BmlParser* p, BmlRunner* r);
extern void qscr_fire_eval(uint32_t foe_idx, uint32_t fire_node, int64_t* dir, int64_t* spd);
extern void qscr_change_apply(uint32_t foe_idx, uint32_t node, uint32_t kind);
extern void qscr_runner_setup(int idx);
Foe* qscr_add_foe_active(Foe* parent, int d, int spd, int color);   /* 定义在后 */
extern uint8_t g_qscr_ok[];
extern int qscr_ctx_init(uint32_t foe_idx, uint32_t prog);

static void qsc1_cb_fire(void* ctx, uint32_t fire_node)
{
    uint32_t fi = (uint32_t)(uintptr_t)ctx;
    Foe* fe;
    const BmlParser* p;
    int64_t dir_v = 0, spd_v = 0;
    Foe* nfe;
    uint32_t ni, k;
    int ha = 0;
    uint32_t q0 = FOE_PROF_TICK();
    if (fi >= FOE_MAX || !foe_live_flag[fi]) return;
    fe = &foes[fi];
    p = foe_barrage(fe->barrage);
    if (!p) return;
    qscr_ctx_bind(fi, p, &g_runner[fi]);
    qscr_fire_eval(fi, fire_node, &dir_v, &spd_v);
    /* **与 CPU 版 Q_FIREV 同构**：按 bullet 定义有无 action/actionRef 分流
     * （有 → active 路径：spc=ACTIVE_BULLET + shapeType + sync_appearance）。
     * 首版一律走 simple，是两臂弹数差 6.5% 的嫌疑之一。 */
    {   uint32_t b = bml_get_child(p, fire_node, BML_N_bullet);
        if (b == BML_NULL) b = bml_get_child(p, fire_node, BML_N_bulletRef);
        if (b != BML_NULL) {
            if (p->nodes[b].name == BML_N_bulletRef) b = p->bulletRef[p->nodes[b].refID];
            if (b < p->hdr->nodeCount) {
                for (k = 0; k < p->nodes[b].childCount; k++) {
                    uint32_t c2 = p->children[p->nodes[b].firstChild + k];
                    if (p->nodes[c2].name == BML_N_action ||
                        p->nodes[c2].name == BML_N_actionRef) { ha = 1; break; }
                }
            }
        }
    }
    nfe = ha ? qscr_add_foe_active(fe, foe_deg_to_unit((fix_t)dir_v),
                                   foe_spd_to_int((fix_t)spd_v), fe->color + 1)
             : qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                                   foe_spd_to_int((fix_t)spd_v), fe->color + 1);
    fe->fireCnt++;
    if (!nfe) { g_q_n_fire++; g_q_t_fire += FOE_PROF_TICK() - q0; return; }
    ni = (uint32_t)foe_index_of(nfe);
    qscr_runner_setup((int)ni);
    if (g_qscr_ok[nfe->barrage]) qscr_ctx_init(ni, nfe->barrage);
    g_q_n_fire++; g_q_t_fire += FOE_PROF_TICK() - q0;
}

static void qsc1_cb_change(void* ctx, uint32_t node, uint32_t kind)
{
    uint32_t fi = (uint32_t)(uintptr_t)ctx;
    const BmlParser* p;
    uint32_t q0 = FOE_PROF_TICK();
    if (fi >= FOE_MAX || !foe_live_flag[fi]) return;
    p = foe_barrage(foes[fi].barrage);
    if (!p) return;
    qscr_ctx_bind(fi, p, &g_runner[fi]);
    qscr_change_apply(fi, node, kind);
    g_q_n_chg++; g_q_t_chg += FOE_PROF_TICK() - q0;
}


/* QSCR 的 active 建弹：复刻 add_foe_active_inner 的**外观/类型语义**，但跳过
 * VM 建立（g_cmd/bml_impl_init）——QSCR 挂自己的 ctx。
 * 差异要点（与 normal 路径）：无 morph 分支、spc=ACTIVE_BULLET、
 * shapeType=(morphCnt>0?0:1)、foe_sync_appearance。 */
Foe* qscr_add_foe_active(Foe* parent, int d, int spd, int color)
{
    Foe* fe;
    int idx;
    g_c_create++;
    fe = foe_get_next();
    if (!fe) return 0;
    copy_spawn(fe, parent, d, spd, color);
    idx = foe_index_of(fe);
    runner_setup(idx);
    g_cmd_used[idx] = 0;              /* QSCR：不走 VM 路径 */
    foe_mark(fe, ACTIVE_BULLET);
    fe->shapeType = (fe->morphCnt > 0) ? 0 : 1;
    foe_sync_appearance(fe);
    if (fe->limiter) fe->limiter->cnt++;
    return fe;
}

/* QSCR 弹的 runner vtable 安装（VM 路径在 runner_setup 里做，QSCR 也必须做——
 * 否则 fx_eval 调 im->runner->get_rand = NULL → 取指失败崩溃）。 */
void qscr_runner_setup(int idx) { runner_setup(idx); }
