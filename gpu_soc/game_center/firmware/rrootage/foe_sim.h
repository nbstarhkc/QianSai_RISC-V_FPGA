/* foe_sim.h — PC 端弹幕仿真器的游戏侧公共部分（foe.cc / foecommand.cc 的移植）。
 *
 * 被 fix_driver.c（单 battery 对拍）与 boss_sim.c（完整 boss 场景）共用。
 * 所有数值沿用原版量纲：pos 单位 1/10000 屏幕像素（FIELD_SCREEN_RATIO），
 * d/spd 是整数（DIV=1024 的角度单位、512=1.0 的速度单位）。
 */
#ifndef FOE_SIM_H
#define FOE_SIM_H

#include "bml_vm.h"

#ifndef FOE_MAX
#define FOE_MAX 1024        /* 板端可用 -DFOE_MAX=N 收小（PC 仿真保持 1024） */
#endif
#define DIV 1024
#define FIELD_SCREEN_RATIO 10000
#define FIELD_WIDTH 320
#define FIELD_HEIGHT 480     /* ship.h：注意是 480（不是屏幕高的一半），
                              * 所以越界阈值 ±FIELD_HEIGHT_8/2 = ±61440，
                              * boss 初始 y = -FIELD_HEIGHT_8/3 = -40960
                              * （对应屏幕 y = 240 + (-40960/10000)*PX = 82，
                              * 与 README 记录的 BOSS 初始位吻合）。 */
#define FIELD_WIDTH_8  (FIELD_WIDTH << 8)
#define FIELD_HEIGHT_8 (FIELD_HEIGHT << 8)
#define COMMAND_SCREEN_SPD_RATE 512
#define COMMAND_SCREEN_VEL_RATE 512
#define BULLET_COLOR_NUM 4
#define BULLET_TYPE_NUM 3
#define MORPH_PATTERN_MAX 8

#define BATTERY 0
#define ACTIVE_BULLET 1
#define BULLET 2
#define NOT_EXIST (-999999)
#define NOT_EXIST_TMP (NOT_EXIST - 1)

struct limiter {
    int cnt, max;
    int on;
};
typedef struct limiter Limiter;

/* ---- barrage 池（每个 .bml 一个 BmlParser；blob 常驻静态内存） ---- */
#define MAX_BARRAGE 160
#define BARRAGE_BLOB_MAX 8192
int foe_load_barrage(const char* path);          /* 返回索引，-1 失败（PC：读文件） */
#ifdef RR_BOARD
/* 板端：直接解析已在内存里的 BMLB blob（不拷贝，parser 指过去） */
int foe_load_barrage_mem(const uint8_t* data, int len);
/* 板端：foes/g_runner/g_cmd 三个大池在 DDR 竞技场里，启动时分配一次 */
void foe_pools_init(void);
#endif
const BmlParser* foe_barrage(int idx);
int foe_barrage_count(void);

/* ---- foe 池 ---- */
/* Hot fields first: foe_move_all + drawBullets touch these every tick/frame.
   The 224 B record lives in DDR with a 4 KiB 1-way D-cache — cold-first cost
   ~7 line fills per scan. Draw used to read morphBulletShape/Size[] in the cold
   tail every bullet (fixed scene: bullet section 28 ms vs shape+angmath+push
   7.6 ms — the missing ~20 ms was this loop: get_deg + 2 float divs + cold
   morph* loads, outside d2_shape's timers). bshape/bsize are the *active*
   appearance, kept in sync with morphBullet*[shapeType] — same values, hot. */
typedef struct Foe {
    int spc;
    int x, y;            /* pos  */
    int px, py;          /* ppos */
    int vx, vy;          /* vel  */
    int mx, my;          /* mv   */
    int d, spd;
    int xReverse;
    int cnt, cntTotal, slowMvCnt;
    fix_t speedRank;
    int color, shapeType, fireCnt;
    int   bshape;        /* = morphBulletShape[shapeType] */
    fix_t bsize;         /* = morphBulletSize[shapeType]  */
    float bsize_f;       /* = (float)bsize * 2^-48, cached at spawn.
                          * qd_of() does int64->float which is a *soft* call
                          * on RV32IMFD (fcvt.s.w only, no fcvt.s.l). Doing it
                          * once per spawn instead of once per draw per frame
                          * is bit-identical (same expression) and removes
                          * ~1000 soft converts/frame at 1000 bullets. */

    fix_t rank;
    int morphCnt, morphHalf, morphType;
    fix_t morphRank;
    int morphIdx[MORPH_PATTERN_MAX];
    int morphBulletShape[BULLET_TYPE_NUM];
    fix_t morphBulletSize[BULLET_TYPE_NUM];
    int morphBarrage[MORPH_PATTERN_MAX];   /* 索引到 barrage 池 */
    int barrage;                           /* 自身 parser 的 barrage 索引 */
    int ikaType;

    Limiter* limiter;
    int grzRng;
} Foe;

#ifdef RR_BOARD
/* 板端：foes 池放在 DDR 竞技场（类型从数组变成指针，用法 foes[i] 不变） */
extern Foe* foes;
#else
extern Foe foes[FOE_MAX];
#endif
/* Shadow of Foe.spc: non-zero exactly when spc != NOT_EXIST. Pool scans probe
   this 1 KiB array instead of touching every 224-byte record in DDR. */
extern uint8_t foe_live_flag[FOE_MAX];

/* P1a（2026-09-28）紧凑弹绘制列表：foe_move_all 末尾把绘制要用的字段打包成
 * 20B/弹 的顺序表，render 阶段零 224B DDR 弹记录随机访问（满池 ~28µs/弹 的
 * 大头）。同时是 RTL 弹渲染前端（docs/phase3_hw_sw_co_design_20260928.md P1）
 * 的协议格式——fetcher 未来直接消费同格式。 */
typedef struct {
    float sx, sy;          /* 屏幕坐标（与 RR_WORLD_POS 同式，y 已取负） */
    float bsize_f;
    uint16_t d, cnt;       /* d = 1023 - get_deg(x-px, y-py)，绘制旋转角 */
    uint8_t  bshape, color;
    uint16_t pad;
} RrDrawEnt;
const RrDrawEnt* foe_draw_list(int* n_out);
int foe_freelist_bad(void);   /* P0 自证：空闲栈占用/内容一致性，bench 报告调用 */

void foe_init(void);
void foe_init_tables(void);      /* 填 sctbl/tantbl（启动时调用一次） */
int  sctbl_shared(int i);        /* degutil.c 的 sctbl（含确定化的越界区） */
int  tantbl_get(int i);          /* degutil.c 的 tantbl */
int  get_deg(int x, int y);      /* degutil.c 的 getDeg */
float get_distance_float(float x, float y);
void foe_srand_msvc(unsigned int s);
Foe* foe_get_next(void);
void foe_remove_forced(Foe* fe);

void foe_clear_zako(void);       /* foe.cc: clearFoesZako（清非 battery 弹） */
void foe_remove(Foe* fe);        /* 带 battery 保护（原版 removeFoe） */
void foe_remove_command(Foe* fe);
int  foe_index_of(const Foe* fe);

void foe_add_normal(Foe* parent, int d, int spd, int color);
void foe_add_active(Foe* parent, int d, int spd, int color, const BmlState* st);
Foe* foe_add_battery(int x, int y, fix_t rank, int d, int spd, int xReverse,
                     const int* morphBarrage, int morphCnt, int morphHalf,
                     fix_t morphRank, fix_t speedRank, int color,
                     const int* bulletShape, const fix_t* bulletSize,
                     Limiter* limiter, int ikaType, int barrage);

/* 每帧：跑 cmd->run()、移动、慢速/越界移除。返回存活 foe 数。 */
int foe_move_all(int tick);
int foe_count_alive(void);   /* 场上子弹数（不含 battery）——日志/密度核对用 */
/* 该槽是否还有未结束的 BML impl（诊断计数用；0 = 无 cmd 或已 end） */
int foe_cmd_live(int idx);
/* foe_move_all 分段墙钟（CLINT ticks）：bml=命令解释，mv=移动+碰撞+出界 */
extern uint32_t g_foe_t_bml, g_foe_t_mv;

/* 可选的 foe×自机 交互回调（IKA 吸收同色弹 / GW 反射）。返回 1 = 该弹被吃掉，
 * foe_move_all 负责移除它。独立工具（boss_sim/fix_driver）不设置即为 NULL。 */
extern int (*g_foe_ship_hit)(Foe* fe);

/* 供 driver 使用的每帧 aim（原版是 getPlayerDeg，driver 里取固定/脚本值） */
extern fix_t g_aim_fix;
extern int g_aim_use_player;   /* 1 = 瞄准自机（原版行为，游戏用） */

/* ---- 单位换算 ---- */
int   foe_deg_to_unit(fix_t deg);        /* create*Bullet: (int)(deg*DIV/360) & 1023 */
int   foe_deg_to_unit_raw(fix_t deg);    /* doChangeDirection: 不掩码 */
int   foe_spd_to_int(fix_t spd);
fix_t foe_unit_to_deg(int d);
fix_t foe_spd_to_fix(int spd);

/* MT19937（mt19937int.c 的接口）+ genmcr.h 的宏 */
void foe_set_seed(unsigned long s);
unsigned long nextRand(void);
/* randN/randNS 的除数来自 boss 巡逻点公式（round 5 时 wx 可以正好为 0），
 * 原版在这里会除零崩溃。保留负除数原有的取模结果，只把 0 变成 1：仍然消耗
 * 一个随机数，后续整条 MT19937 序列与原来完全一致。 */
static inline int randN(int n)  { return (int)(nextRand() >> 5) % (n ? n : 1); }
static inline int randNS(int n) { return ((int)(nextRand() >> 5) % (n ? (n << 1) : 1)) - n; }
#define absN(a)   ((a) < 0 ? -(a) : (a))

/* 定点辅助（boss 参数计算用） */
fix_t foe_f_sqrt(fix_t x);

#endif /* FOE_SIM_H */
