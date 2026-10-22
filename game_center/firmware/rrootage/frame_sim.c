/* frame_sim.c — 整帧路径：游戏逻辑 → draw2（他们的渲染）→ blit2（我们的引擎）→ framebuffer。
 *
 * 这就是"在 PC 上模拟板子环境"跑完整游戏：游戏侧（BulletML 定点 VM / boss / foe / 自机 /
 * 碎片）一行不改，只是把渲染从 Python 合成器换成经过 blit_dma_v2 命令流的路径，
 * 于是能回答两个只能上板回答的问题：一帧要发多少条命令、引擎吞吐够不够。
 *
 * 用法：
 *   frame_sim <barrage_root> <frames> [stage] [mode] [--ppm-dir DIR] [--stride N] [--quiet]
 * 输出：
 *   stdout   每帧一行：tick / 命令数 / 包围盒像素 / 引擎执行统计 / 累计
 *   --ppm-dir 每帧一张 PPM（P6 640x480）
 */
#define BOSS_SIM_NO_MAIN
#ifdef RR_BOARD
#include "rr_board.h"

#ifdef RR_BOSS_PROF
uint32_t g_bp_wing, g_bp_line, g_bp_star, g_bp_core;
static inline uint32_t bp_tick(void) { return blit2_hal_tick(); }
#else
static inline uint32_t bp_tick(void) { return 0u; }
#endif
#ifndef RR_GAME_CENTER
#include "blit2.h"
#endif
#include <math.h>
#endif
/* PERF mode state. The element-table scene keeps the normal boss/stage/HUD;
   only the barrage content comes from elem_step()/elem_draw(). */
int g_perf_mode;
#ifdef RR_SOA
/* PERF element scene (stream firmware only). The boss/stage/HUD are the normal
   ones; these drive the simplified-logic barrage. */
void elem_reset(void); void elem_set_target(int); void elem_add_target(int);
void elem_add_size(float); int elem_display_px(void); void elem_bench_restart(void);
void elem_step(int,int); void elem_set_pattern(int); void elem_next_pattern(void);
int elem_live_count(void); void elem_draw(void);
#endif
#include "boss_sim.c"

#include "draw2_sim.h"
#include "letter_sim.h"
#include "shot_sim.h"

#define BG_PLANES 3
typedef struct { int xn, yn; float w, h, z, d1; float mx, my; const char* cell; int alpha; } BgPlane;
static BgPlane g_bg[BG_PLANES] = {
    { 8, 16, 3.0f, 2.0f, -10.0f,    0.0f, 0.00f, 0.05f, "line_bg0", 100 },
    { 8, 16, 3.0f, 2.0f, -10.0f,   32.0f, 0.04f, 0.05f, "line_bg1", 50 },
    { 8, 16, 3.0f, 2.0f, -10.0f, 1024.0f - 32.0f, -0.04f, 0.05f, "line_bg1", 50 },
};
static float g_bg_ox[BG_PLANES], g_bg_oy[BG_PLANES];
/* 平铺背景（1 层 1 条 COPY 命令）。实测：ADD 版 8.1M cycles（要读 dst），
 * COPY + 预乘清屏色版 ~1.0M；视觉相同的前提是背景紧跟整屏清屏之后画。 */
static int g_bg_tiled = 1;
static uint32_t g_bg_tiles[3];
void rr_grid_colors(uint32_t* colors){
    for(int p=0;p<3;p++)colors[p]=*(const uint32_t*)(uintptr_t)g_bg_tiles[p];
}



/* Q16.48 -> double */
uint32_t g_n_qd;   /* QD 调用次数（性能诊断） */
/* Q16.48 -> float。原版是 (double)v / 2^48：RV32 上是软 double 除法，而 boss 的
 * 翼板/骨架循环每帧要几千次 —— 实测这是命令生成段的头号开销。渲染只需要
 * 1/65536 的精度，取高 32 位（Q16.16）再乘 2^-16 即可，误差 < 1.6e-5
 * （世界单位）≈ 0.0006 px。 */
static inline float qd_of(int64_t v)
{ ++g_n_qd; return (float)(int32_t)(v >> 32) * (1.0f / 65536.0f); }
#define QD(v) qd_of(v)

/* ---- 关卡参数（attractmanager.c: initStageState）---- */
#define STAGE_NUM 40
#define SAME_RANK_STAGE_NUM 4
#define RANK_UP_BASE 1.25
static fix_t stageRank;
static int   stageSeed;
static void init_stage_state(int stg)
{
    float rb = 0, rank = 0.1f;
    int rn = stg / SAME_RANK_STAGE_NUM, sn = stg % SAME_RANK_STAGE_NUM, i;
    if (sn == SAME_RANK_STAGE_NUM - 1) stageSeed = (int)(nextRand() & 0x7fffffff);
    else stageSeed = stg * 10357 + 5449 + mode * 947;
    for (i = 0; i < rn; i++) { rb += RANK_UP_BASE; rank += rb; }
    if (stg >= STAGE_NUM || stg < 0) rank = 0;
    /* 先乘后取整：rank 是浮点（stage 0 = 0.1），(fix_t)rank 会截成 0，
       再移位仍是 0 → createBoss 里 tr=0 → 所有攻击 NOT_EXIST → boss 不发弹。 */
    stageRank = (fix_t)((double)rank * 281474976710656.0);
}

/* ---- 翼板（boss.cc: drawBossWing -> drawSquare；世界坐标，z 带透视）----
 * 颜色必须用 boss.r/g/b（原版 drawBossWing 传的就是它）：boss 受击时
 * moveBoss 会把 boss.r/g/b 改成 (shape.r/2, 255, shape.b/2)，整只 boss 连翼板一起闪绿。
 * 写成常量 240,240,120 会让翼板不跟着闪（骨架线恰好等于常量所以看不出来）。 */
/* s16.16 乘法（draw2_sim.c 里的 mul16 是本文件的私有实现，这里不能直接用） */
static inline int32_t qmul16(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 16); }

/* 入参是 s16.16 世界坐标（Q16.16）：整条翼板路径不碰浮点。 */
static void draw_wing_engine(BossTree* bt, int j,
                             int32_t x1q, int32_t y1q, int32_t z1q,
                             int32_t x2q, int32_t y2q, int32_t z2q, int32_t szq)
{
    int i;
    if (szq <= 65) return;                     /* 原版 sz <= 0.001 */
    for (i = 0; i < bt->wing[j].wingNum; i++) {
        /* 角点 = 端点 + 偏移*sz，全部 s16.16 定点 */
        int32_t ax0 = qmul16(bt->wing[j].qx[i][0], szq);
        int32_t ay0 = qmul16(bt->wing[j].qy[i][0], szq);
        int32_t az0 = qmul16(bt->wing[j].qz[i][0], szq);
        int32_t ax1 = qmul16(bt->wing[j].qx[i][1], szq);
        int32_t ay1 = qmul16(bt->wing[j].qy[i][1], szq);
        int32_t az1 = qmul16(bt->wing[j].qz[i][1], szq);
        d2_square_q(x2q, y2q, z2q, x1q, y1q, z1q,
                    x1q + ax0, y1q + ay0, z1q + az0,
                    x2q + ax1, y2q + ay1, z2q + az1);
    }
}

static void draw_ewing_engine(BossTree* bt, int j,
                              int32_t x1q, int32_t y1q, int32_t z1q,
                              int32_t x2q, int32_t y2q, int32_t z2q, int32_t szq)
{
    int i;
    if (szq <= 65) return;
    for (i = 0; i < bt->eWing[j].wingNum; i++) {
        int32_t ax0 = qmul16(bt->eWing[j].qx[i][0], szq);
        int32_t ay0 = qmul16(bt->eWing[j].qy[i][0], szq);
        int32_t az0 = qmul16(bt->eWing[j].qz[i][0], szq);
        int32_t ax1 = qmul16(bt->eWing[j].qx[i][1], szq);
        int32_t ay1 = qmul16(bt->eWing[j].qy[i][1], szq);
        int32_t az1 = qmul16(bt->eWing[j].qz[i][1], szq);
        d2_square_q(x2q, y2q, z2q, x1q, y1q, z1q,
                    x1q + ax0, y1q + ay0, z1q + az0,
                    x2q + ax1, y2q + ay1, z2q + az1);
    }
}

static int g_back_fb = 0;   /* 本帧要画的 buffer */
static int g_last_fb = 0;   /* 刚画完的 buffer（导出用） */

static void bg_move(void)
{
    int p;
    for (p = 0; p < BG_PLANES; p++) {
        g_bg_ox[p] -= g_bg[p].mx;
        if (g_bg_ox[p] < 0) g_bg_ox[p] += g_bg[p].w;
        if (g_bg_ox[p] >= g_bg[p].w) g_bg_ox[p] -= g_bg[p].w;
        g_bg_oy[p] -= g_bg[p].my;
        if (g_bg_oy[p] < 0) g_bg_oy[p] += g_bg[p].h;
        if (g_bg_oy[p] >= g_bg[p].h) g_bg_oy[p] -= g_bg[p].h;
    }
}

/* 原版背景铺满 640 宽，但紧接着 drawSideBoards 用黑板盖住 x<160 与 x>480
 * —— 可见结果就是"战场内是网格、两侧是黑板"。所以这里直接只画战场子矩形：
 * 每帧少写 2×(160×480) 像素，观感一致（两侧留给清屏色，接近黑）。 */
#define BG_FIELD_X 160
#define BG_FIELD_W 320

static void draw_background(void)
{
    int p, i;
    if (g_bg_tiled) {
        for (p = 0; p < BG_PLANES; p++) {
            BgPlane* pl = &g_bg[p];
            float px0 = -(float)pl->xn * pl->w * 0.5f;
            float py0 = -(float)pl->yn * pl->h * 0.5f;
            d2_bg_plane_tile(g_bg_tiles[p], pl->d1 * 360.0f / 1024.0f,
                             px0 + g_bg_ox[p], py0 + g_bg_oy[p], pl->w, pl->h,
                             BG_FIELD_X, 0, BG_FIELD_W, FB_H, d2_clear_color());
        }
        return;
    }
    for (p = 0; p < BG_PLANES; p++) {
        BgPlane* pl = &g_bg[p];
        float px0 = -(float)pl->xn * pl->w * 0.5f;
        float py0 = -(float)pl->yn * pl->h * 0.5f;
        float m = 15.0f / (15.0f - pl->z);
        float th = pl->d1 * 360.0f / 1024.0f * 3.14159265f / 180.0f;
        float cs = cosf(th), sn = sinf(th);
        float x, y;
#define BGP(wx, wy) do {         float rx = (wx) * cs - (wy) * sn, ry = (wx) * sn + (wy) * cs;         bx1 = 320.0f + rx * m * D2_PX; by1 = 240.0f - ry * m * D2_PX; } while (0)
        float bx1, by1, bx2, by2;
        x = px0 + g_bg_ox[p];
        for (i = 0; i < pl->xn; i++) {
            BGP(x, py0 + g_bg_oy[p]);
            { float ax = bx1, ay = by1; BGP(x, py0 + g_bg_oy[p] + pl->h * pl->yn);
      if (!d2_bg_line_axis(ax, ay, bx1, by1, 0,0,0, pl->alpha))
          d2_bg_line(ax, ay, bx1, by1, pl->cell, 0,0,0, pl->alpha); }
            x += pl->w;
        }
        y = py0 + g_bg_oy[p];
        for (i = 0; i < pl->yn; i++) {
            BGP(px0 + g_bg_ox[p], y);
            { float ax = bx1, ay = by1; BGP(px0 + g_bg_ox[p] + pl->w * pl->xn, y);
      if (!d2_bg_line_axis(ax, ay, bx1, by1, 0,0,0, pl->alpha))
          d2_bg_line(ax, ay, bx1, by1, pl->cell, 0,0,0, pl->alpha); }
            y += pl->h;
        }
#undef BGP
        (void)bx2; (void)by2;
    }
}

/* ---------------- boss（对应 render_sim.draw_boss） ---------------- */
extern int g_rr_skip_boss, g_rr_skip_hud;   /* 归因探针（rr_port.c） */
static void draw_boss_engine(void)
{
    int t, j, k;
    if (g_rr_skip_boss) return;
#ifdef RR_BOSS_PROF
    uint32_t bp_t0 = bp_tick();
#endif
    int state = boss.state, stateCnt = boss.stateCnt;
    float bdf = (float)bossShape.diffuse;
    float bxw = (float)boss.x / FIELD_SCREEN_RATIO;
    float byw = -(float)boss.y / FIELD_SCREEN_RATIO;
    /* s16.16 世界坐标（去浮点路径用）。byq 已含 y 方向取负，与原版 byw 同义。 */
    int32_t bxq = (int32_t)(((int64_t)boss.x << 16) / FIELD_SCREEN_RATIO);
    int32_t byq = (int32_t)(((int64_t)(-boss.y) << 16) / FIELD_SCREEN_RATIO);
    if (bdf > 0 && state < DESTROIED) {
        d2_star(1, bxw, byw, 0.0f, (int)bdf, (int)bdf, (int)bdf, (bdf + 256.0f) / 500.0f);
        d2_star(1, bxw, byw, 0.0f, (int)bdf, (int)bdf, (int)bdf, (bdf + 128.0f) / 500.0f);
    }
    for (t = 0; t < boss.batteryGroupNum; t++) {
        BossTree* bt = &bossShape.tree[t];
        int bpn = bt->posNum - 1;
        int crBpn = 0, crBpl = 0;
        if (state == CREATING || state == CHANGE) {
            crBpn = (bpn + 1) * (BOSS_PATTERN_CHANGE_CNT - stateCnt - 1) / BOSS_PATTERN_CHANGE_CNT;
            { int per = BOSS_PATTERN_CHANGE_CNT / (bpn + 1);
              crBpl = per ? 255 - (stateCnt % per * 256) / per : 0; }
        }
        for (j = 0; j < bpn; j++) {
            float x1, y1, z1, x2, y2, z2;
            int32_t X1q, Y1q, Z1q, X2q, Y2q, Z2q;
            float fq;
            /* boss.cc: x2 = x + bt->x[j+1]（x = boss.x/RATIO），y2 = y - bt->y[j+1]
             * （y = -boss.y/RATIO，世界 y 向上）；bt->y 是"向下"的树坐标。 */
            x1 = bxw + bt->fp[j][0];     y1 = byw - bt->fp[j][1];     z1 = bt->fp[j][2];
            x2 = bxw + bt->fp[j + 1][0]; y2 = byw - bt->fp[j + 1][1]; z2 = bt->fp[j + 1][2];
            X1q = bxq + bt->qfp[j][0];     Y1q = byq - bt->qfp[j][1];     Z1q = bt->qfp[j][2];
            X2q = bxq + bt->qfp[j + 1][0]; Y2q = byq - bt->qfp[j + 1][1]; Z2q = bt->qfp[j + 1][2];
            if (state == CREATING) {
                fq = (float)crBpl / 256.0f;
                if (j == crBpn) {
                    d2_line_part_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240, crBpl);
                } else if (j < crBpn) {
                    d2_line_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240);
                }
                if (crBpn == bpn) draw_wing_engine(bt, j, X1q, Y1q, Z1q, X2q, Y2q, Z2q,
                                                   (int32_t)(((int64_t)crBpl << 16) / 255));
                (void)fq;
            } else if (state == CHANGE) {
                d2_line_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240);
                if (crBpn == bpn) draw_wing_engine(bt, j, X1q, Y1q, Z1q, X2q, Y2q, Z2q,
                                                   (int32_t)(((int64_t)crBpl << 16) / 128));
            } else if (state == ATTACKING || state == LAST_ATTACK || state == DESTROIED) {
                d2_line_q(X1q, Y1q, Z1q, X2q, Y2q, Z2q, 240);
#ifdef RR_BOSS_PROF
                { uint32_t bp_t0 = bp_tick();
                draw_wing_engine(bt, j, X1q, Y1q, Z1q, X2q, Y2q, Z2q, (int32_t)(bt->wing[j].size >> 32));
                g_bp_wing += bp_tick() - bp_t0; }
#else
                draw_wing_engine(bt, j, X1q, Y1q, Z1q, X2q, Y2q, Z2q, (int32_t)(bt->wing[j].size >> 32));
#endif
            }
            if (bt->diffuse > 0 && state != CHANGE && state < DESTROIED) {
                float df = (float)bt->diffuse;
                d2_star(0, x2, y2, z2, (int)df, (int)df, (int)df, (df + 256.0f) / 900.0f);
                d2_star(0, x2, y2, z2, (int)df, (int)df, (int)df, (df + 128.0f) / 900.0f);
            }
        }
        /* 端点 + eWing */
        {
            float lx = bxw + bt->fp[bpn][0], ly = byw - bt->fp[bpn][1], lz = bt->fp[bpn][2];
            int32_t lxq = bxq + bt->qfp[bpn][0];
            int32_t lyq = byq - bt->qfp[bpn][1];
            int32_t lzq = bt->qfp[bpn][2];
            for (j = 0; j < bt->epNum; j++) {
                float ex = bxw + bt->fex[j][0], ey = byw - bt->fex[j][1], ez = bt->fex[j][2];
                int32_t exq = bxq + bt->qfex[j][0];
                int32_t eyq = byq - bt->qfex[j][1];
                int32_t ezq = bt->qfex[j][2];
                if (state == CREATING) {
                    if (crBpn == bpn) {
                        d2_line_part_q(lxq, lyq, lzq, exq, eyq, ezq, 220, crBpl);
                        draw_ewing_engine(bt, j, lxq, lyq, lzq, exq, eyq, ezq,
                                          (int32_t)(((int64_t)crBpl << 16) / 255));
                    }
                } else if (state == CHANGE) {
                    d2_line_q(lxq, lyq, lzq, exq, eyq, ezq, 220);
                    if (crBpn == bpn) draw_ewing_engine(bt, j, lxq, lyq, lzq, exq, eyq, ezq,
                                                        (int32_t)(((int64_t)crBpl << 16) / 128));
                } else if (state == ATTACKING || state == LAST_ATTACK || state == DESTROIED) {
                    d2_line_q(lxq, lyq, lzq, exq, eyq, ezq, 220);
                    draw_ewing_engine(bt, j, lxq, lyq, lzq, exq, eyq, ezq,
                                      (int32_t)(bt->eWing[j].size >> 32));
                }
                if (bt->diffuse > 0 && state != CHANGE && state < DESTROIED) {
                    float df = (float)bt->diffuse;
                    d2_star(1, ex, ey, ez, (int)df, (int)df, (int)df, (df + 256.0f) / 640.0f);
                }
            }
        }
    }
    d2_core(bxw, byw, boss.cnt, boss.r, boss.g, boss.b);
    (void)k;
#ifdef RR_BOSS_PROF
    g_bp_core += bp_tick() - bp_t0;
#endif
}

#ifdef RR_BOARD

int g_in_dx, g_in_dy, g_in_btn, g_in_btn2;   /* UART 输入（板端主循环每帧更新） */
static int g_menu_dx;              /* 板载 KEY2/KEY4 在标题里的选关步进 */
#ifndef RR_TITLE_DEFAULT_STAGE
#define RR_TITLE_DEFAULT_STAGE 0     /* 原版 rr.c: initTitleAtr() 里 slcStg = hiScore.stage，
                                      * 新档 hiScore.stage = 0（attractmanager.c:48）——所以从第 1 关开始，
                                      * 而不是弹幕最密的 stage 16（那是早先为了演示性能才选的默认）。 */
#endif
static int g_shot_req = 0;          /* 'P' 触发：原样 dump 当前显示帧 */
static int g_kill_req = 0;          /* 'k' 触发：立刻 destroyBoss（爆炸压测） */
static int g_disp_fb = 0;           /* 正在显示的 framebuffer（present 的那个） */
static int g_done_fb = 0;           /* 刚画完、等 present 的那块 */
#ifndef MODE_NUM
#define MODE_NUM 5
#endif
static void title_draw(void);       /* 定义在后面（壳的状态机那一段） */
static void gameover_draw(void);
static int g_shell_status = 1;      /* 0=TITLE 1=IN_GAME 2=GAMEOVER 3=STAGE_CLEAR */
/* render_frame 分节计时（板端）：定位"命令生成"到底花在哪一段 */
#ifdef RR_BULLET_PROF
extern uint32_t g_t_shape, g_t_angmath, g_t_push;   /* 定义在 draw2_sim.c */
#endif
#ifdef RR_FRAG_PROF
extern uint32_t g_n_fragdraw, g_n_seg, g_t_line, g_t_ec;
#endif
#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;
/* 每次真正做乘/除（去掉 ×1/×0 早退）都计数，不论走 QMTH 还是软件；
 * g_t_vm = foe_move_all 里 bml_impl_run 的 rdcycle 周期（VM 占 foe 段多少）。 */
uint32_t g_p_fmul, g_p_fdiv, g_t_vm;
#endif
uint32_t g_sec[16];
/* Per-frame maxima (ticks) over the telemetry window. Averages hide explosion
   spikes; RRPX reports these so we tune worst-case frames, not mean FPS. */
uint32_t g_sec_max[16];
uint32_t g_frame_max;      /* worst whole-frame wall time this window */
uint32_t g_n_cmd_max, g_n_frag_max;
/* Ring back-pressure attributed to the section that was running when the CPU
   blocked: g_sec[i] alone cannot tell which drawing phase starves the engine. */
uint32_t g_stall[16];
/* Frame-loop phase totals (ticks). The section timers only cover the logic step
   and render_frame, so a frame that exceeds their sum is spending the rest in
   the input poll, the batch handoff or the 60 Hz pacing loop. */
uint32_t g_loop[4];
extern uint32_t stage_eng[8];
static uint32_t g_sec_t;
static uint32_t g_stall_t;
/* 时间源：默认 CLINT（墙钟 10ns/tick）；-DRR_SEC_RDCYCLE 改用 CPU 的 rdcycle。
 * 两者差异巨大 ⇒ CLINT 读被总线仲裁拖慢，分节数据量的是墙钟而不是 CPU 忙碌。 */
#ifdef RR_SEC_RDCYCLE
static inline uint32_t sec_clock(void) { uint32_t c; __asm__ volatile("rdcycle %0" : "=r"(c)); return c; }
#else
static inline uint32_t sec_clock(void) { return blit2_hal_tick(); }
#endif
#define SEC(i)  do { uint32_t _t = sec_clock(), _s = stage_eng[0]; g_sec[i]   += _t - g_sec_t; \
                     g_stall[i] += _s - g_stall_t; g_sec_t = _t; g_stall_t = _s; } while (0)
#define SECU(i) do { uint32_t _t = sec_clock(), _s = stage_eng[0]; g_sec[8+(i)] += _t - g_sec_t; \
                     g_stall[8+(i)] += _s - g_stall_t; g_sec_t = _t; g_stall_t = _s; } while (0)
#else
#include <time.h>
static double g_sec_us[16];
static clock_t g_sec_clk;
#define SEC(i)  do { clock_t _c = clock(); g_sec_us[i]   += (double)(_c - g_sec_clk) * 1e6 / CLOCKS_PER_SEC; g_sec_clk = _c; } while (0)
#define SECU(i) do { clock_t _c = clock(); g_sec_us[8+(i)] += (double)(_c - g_sec_clk) * 1e6 / CLOCKS_PER_SEC; g_sec_clk = _c; } while (0)
#endif

/* ---------------- 每帧渲染（顺序照 rr.c 的 IN_GAME 分支） ---------------- */
static void render_frame(void)
{
    int i;
    d2_begin_frame(blit2_fb(g_back_fb));
#ifdef RR_BOARD
    g_sec_t = sec_clock(); g_stall_t = stage_eng[0];
#else
    g_sec_clk = clock();
#endif
    if (getenv("RR_BOSS_ONLY")) { d2_clear(5,7,13); draw_boss_engine(); SEC(1); return; }
#ifdef RR_BOARD
    if((blit2_ext_features & 1u) && g_bg_tiled) {
        d2_set_clear_color(5,7,13);
        /* 游戏内两侧是静态底色：只写场地。换状态后必须先做满 4 帧全宽 —— 三缓冲有 3 块
         * framebuffer，只擦 2 帧会漏掉一块，那块的两侧会永久留着上一状态的内容
         * （实测：标题的提示串残影一直挂在两侧 [41,563)）。*/
        {
            static int last_st = -1, full = 4;
            if (g_shell_status != last_st) { last_st = g_shell_status; full = 4; }
            else if (full > 0) full--;
            {   /* 边带 32px：BG3 只重画 [128,512)，所以绘制也必须裁到同一段，
                 * 否则溢出像素没人擦（弹幕会永久堆在两侧）。*/
                int fo = 0;
#ifndef RR_NO_BG3FIELD
                fo = (g_shell_status == 1 && full == 0) ? 1 : 0;
#endif
                d2_bg3_set_field_only(fo);
                d2_set_clip_x(fo ? 128 : 0, fo ? 512 : FB_W);
            }
        }
        d2_bg_collect(1); draw_background(); d2_bg_collect(0);
        d2_bg3_submit();
    } else
#endif
    { d2_clear(5,7,13); draw_background(); }
    SEC(0);
#ifdef RR_BG_AUDIT
    return;
#endif
#ifdef RR_BOSS_TWICE
{   /* 同一帧画两遍：第二遍数据已在 D-cache 里 —— 若快得多，说明这段是内存延迟瓶颈 */
    static uint32_t bs1, bs2, bs2n;
    uint32_t tA = blit2_hal_tick();
    draw_boss_engine();
    uint32_t tB = blit2_hal_tick();
    uint32_t sv = blit2.desc_count;
    draw_boss_engine();
    uint32_t tC = blit2_hal_tick();
    blit2.desc_count = sv;
    bs1 += tB - tA; bs2 += tC - tB; bs2n++;
    if ((bs2n & 31u) == 0u) {
        rr_printf("[rr] BOSS 冷 %u us / 热 %u us\n",
                  (unsigned)(bs1 / (100u * 32u)), (unsigned)(bs2 / (100u * 32u)));
        bs1 = bs2 = 0u;
    }
}
#else
    draw_boss_engine();
#endif
    SEC(1);
    /* drawLasers（原版 TITLE/GAMEOVER 不画自机相关的东西） */
#ifdef RR_BOARD
    if (g_shell_status == 1 || g_shell_status == 3)
#endif
    for (i = 0; i < LASER_MAX; i++) {
        if (lasers[i].cnt == NOT_EXIST) continue;
        d2_laser((float)ship.x / FIELD_SCREEN_RATIO,
                 -(float)(ship.y + lasers[i].y) / FIELD_SCREEN_RATIO,
                 (float)laserWidth / FIELD_SCREEN_RATIO, 4096.0f / FIELD_SCREEN_RATIO,
                 lasers[i].color, (lasers[i].color + 12) & 255,
                 (lasers[i].color + 24) & 255, (lasers[i].color + 36) & 255,
                 lasers[i].cnt, lasers[i].cnt > 1 ? 1 : (lasers[i].cnt == 1 ? 0 : 2));
    }
    SEC(2);
#ifdef RR_BOARD
    if (g_shell_status == 1 || g_shell_status == 3)
#endif
    drawShots();                                    /* drawShots（IKA/GW 的自机弹） */
    /* drawFrags（TITLE 不画碎片） */
#ifdef RR_BOARD
    if (g_shell_status != 0)
#endif
    {
        const Frag* fp = frag_pool();
        for (i = frag_next(0); i < FRAG_MAX; i = frag_next(i + 1)) {
            int c;
            if (fp[i].cnt <= 0) continue;
            c = fp[i].cnt & (FRAG_COLOR_NUM - 1);
            d2_frag(QD(fp[i].x), QD(fp[i].y), QD(fp[i].z), QD(fp[i].width),
                    fp[i].r[c], fp[i].g[c], fp[i].b[c], 255, fp[i].d1, fp[i].d2,
                    fp[i].cp, c);
        }
    }
    SEC(3);
    /* drawShip */
#ifdef RR_BOARD
    if (g_shell_status == 1 || g_shell_status == 3)
#endif
    {
        int ic = ship.invCnt & 31;
        int inv = (ic > 0 && ic < 16) ? 1 : 0;
        d2_ship_shape((float)ship.x / FIELD_SCREEN_RATIO, -(float)ship.y / FIELD_SCREEN_RATIO,
                      player_ship_deg(), inv);
    }
    SEC(4);
    /* drawBullets */
    for (i = 0; i < FOE_MAX; i++) {
        Foe* fe = &foes[i];
        if (!foe_live_flag[i] || fe->spc == BATTERY) continue;
        /* 1/10000 世界单位 → s16.16：乘 429497 再右移 16（=65536/10000 的 Q16 倒数） */
        d2_shape_q((int32_t)(((int64_t)fe->x * 429497) >> 16),
                   -(int32_t)(((int64_t)fe->y * 429497) >> 16),
                   (int32_t)(fe->bsize >> 32),
                   1023 - get_deg(fe->x - fe->px, fe->y - fe->py), fe->cnt,
                   fe->bshape, fe->color % BULLET_COLOR_NUM);
    }
    SEC(5);
    /* drawBossState（原版只在 IN_GAME / STAGE_CLEAR 画） */
    if (g_rr_skip_hud) goto hud_done;
#ifdef RR_BOARD
    if (g_shell_status == 1 || g_shell_status == 3)
#endif
    if (boss.state >= ATTACKING) {
        /* DESTROIED 后闪烁：cnt&31<16 时才画 */
        if (boss.state < DESTROIED || (boss.cnt & 31) < 16)
            time_draw_center(bossTimer, 470, 44, 10, 210, 240, 210);
    }
    if (boss.state < DESTROIED) {
        int wd = (boss.state == CREATING)
               ? boss.shield * 300 / BOSS_SHIELD_MAX * (BOSS_PATTERN_CHANGE_CNT - boss.stateCnt) / BOSS_PATTERN_CHANGE_CNT
               : boss.shield * 300 / BOSS_SHIELD_MAX;
        int cwd = boss.patternChangeShield * 300 / BOSS_SHIELD_MAX;
        if (wd > 0) d2_box(180.0f + wd / 2.0f, 24.0f, wd / 2.0f, 6.0f, 240, 240, 210);
        num_draw_center(boss.shield, 176 + wd, 10, 6, 210, 210, 240);
        if (wd > cwd) num_draw_center(boss.patternChangeShield, 176 + cwd, 10, 6, 240, 210, 210);
    }
#ifdef RR_BOARD
    if (g_shell_status == 0) title_draw();          /* TITLE：logo + 关卡格子 */
    else if (g_shell_status == 2) gameover_draw();  /* GAME OVER 文字 */
#endif
hud_done:
    SEC(6);   /* 6 = HUD/文字 */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
    d2_flush_boxes();
#endif
}

/* ---------------- PPM 输出 ---------------- */
static void write_ppm(const char* path)
{
    FILE* f = fopen(path, "wb");
    const uint8_t* fb = blit2_ddr() + (blit2_fb(g_last_fb) - DDR_BASE);
    int y, x;
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "P6\n%d %d\n255\n", FB_W, FB_H);
    for (y = 0; y < FB_H; y++)
        for (x = 0; x < FB_W; x++) {
            const uint8_t* p = fb + (size_t)y * FB_STRIDE + (size_t)x * 4;   /* BGRA */
            uint8_t rgb[3] = { p[2], p[1], p[0] };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

#ifdef RR_BOARD
/* ================= 板端入口 =================
 * 与 PC 的 main 共用同一个 render_frame、同一份游戏逻辑，差别只有：
 *   资源从预烘 blob 来（rr_assets_load）、大池在 DDR 竞技场、每帧 present + 等 vsync。
 * 关卡固定 stage 3 / mode NORMAL（与最终对比图同一口径）。 */
#ifndef RR_STAGE
#define RR_STAGE 3
#endif
#ifndef RR_MODE
#define RR_MODE 0
#endif

/* ---------------- 壳：TITLE / IN_GAME / GAMEOVER / STAGE_CLEAR ----------------
 * 照 rr.c 的 status 机与 attractmanager.c 的标题菜单/结算画面。 */
#define ST_TITLE     0
#ifdef RR_PERF_REPLAY
/* Fixed simulation ticks and an explicit boss destruction event allow A/B
 * comparison independent of renderer speed. Only benchmark builds use this.
 * Buffer measurements in DDR; never block on UART inside a measured frame. */
#define PERF_FRAMES 240
static struct { uint32_t upd,build,submit,total,cmds,frag,crc; } perf_rows[PERF_FRAMES];
#endif
#define ST_INGAME    1
#define ST_GAMEOVER  2
#define ST_CLEAR     3
#define STG_BOX_SIZE 21
#define STG_BOX_NUM  (MODE_NUM + STAGE_NUM + 1)
#define QUIT_STAGE_NUM STAGE_NUM
static int g_status = ST_TITLE, g_slcStg, g_slcMode = RR_MODE;
#ifdef RR_SOA
static int g_perf_style = 0;
extern void rr_perf_apply(int);
#endif
static int g_actual_stage, g_actual_mode;
static int g_goCnt, g_clearCnt, g_titleCnt, g_demoStg;
static int g_stageX[STG_BOX_NUM], g_stageY[STG_BOX_NUM];

static void title_grid_init(void)      /* attractmanager.c: initAttractManager */
{
    int i, j, x, y, s = 0;
    y = 172;
    for (i = 0; i < 12; i++, y += (int)(STG_BOX_SIZE * 1.2f)) {
        x = 180;
        if (i < 11) {
            for (j = 0; j < SAME_RANK_STAGE_NUM; j++, s++, x += (int)(STG_BOX_SIZE * 1.2f)) {
                g_stageX[s] = x; g_stageY[s] = y;
            }
        } else { g_stageX[s] = x; g_stageY[s] = y;
                 g_stageX[s + 1] = x + (int)(STG_BOX_SIZE * 1.2f); g_stageY[s + 1] = y; }
    }
}

/* 最炫关卡（“满天飞”示范关）：PC 逐关实测 40 关 × 4 模式的峰值在场弹数，
 * 每模式取前三。标题里画成放大 + 金色，方便直接选来演示性能。 */
static const int g_hot_stages[4][3] = {
    { 18, 16, 15 },   /* NORMAL：峰值 647 / 520 / 511 弹 */
    { 33, 17, 30 },   /* PSY   ：1017 / 815 / 566 */
    { 26, 33, 35 },   /* IKA   ： 654 / 619 / 549 */
    { 24, 28, 20 },   /* GW    ：1020 / 1020 / 930 */
};
static int stage_is_hot(int stg)
{
    int i;
    if (stg < 0 || stg >= STAGE_NUM || g_slcMode < 0 || g_slcMode >= 4) return 0;
    for (i = 0; i < 3; i++) if (stg == g_hot_stages[g_slcMode][i]) return 1;
    return 0;
}

/* attractmanager.c: drawTitle（格子 + 选中框呼吸 + 标题 logo + 文字） */
static void title_draw(void)
{
    static const char* mdChr[5] = { "NORMAL MODE", "PSY MODE", "IKA MODE", "GW MODE", "PERF MODE" };
    static const int mdChrX[5] = { 270, 330, 330, 350, 350 };
    int i, r, g, b, sx, sy;
    d2_title_logo(350, 78, 470, 114);
    for (i = -MODE_NUM; i < STAGE_NUM + 1; i++) {
        if (i < 0) {
            if (MODE_NUM + i == g_slcMode) { r = 100; g = 100; b = 240; } else { r = 150; g = 150; b = 200; }
        } else if (i < QUIT_STAGE_NUM) { r = 210; g = 210; b = 240; }
        else { r = 210; g = 210; b = 240; }
        sx = g_stageX[i + MODE_NUM]; sy = g_stageY[i + MODE_NUM];
        if (i == g_slcStg) {
            int sz = STG_BOX_SIZE * 3 / 2;
            if (g_titleCnt < 16) sz = sz * g_titleCnt / 16;
            if (stage_is_hot(i)) { r = 250; g = 215; b = 70; }   /* 最炫关卡：选中时也保持金色 */
            d2_box((float)sx, (float)sy, sz / 2.0f, sz / 2.0f, r, g, b);
            if (i < 0) letter_draw(10 + MODE_NUM + i, sx, sy, sz * 3 / 10, 0, 150, 150, 240);
            else if (i < QUIT_STAGE_NUM) num_draw_center(i + 1, sx + sz / 2, sy, sz / 4, 210, 210, 240);
            else letter_draw('Q' - 'A' + 10, sx, sy, sz * 3 / 10, 0, 210, 210, 240);
        } else if (stage_is_hot(i)) {          /* 最炫关卡：放大 1.7 倍 + 金色 */
            d2_box((float)sx, (float)sy, STG_BOX_SIZE * 0.42f, STG_BOX_SIZE * 0.42f,
                   250, 205, 60);
        } else {
            d2_box((float)sx, (float)sy, STG_BOX_SIZE / 4.0f, STG_BOX_SIZE / 4.0f,
                   r * 2 / 3, g * 2 / 3, b * 2 / 3);
        }
    }
    letter_string(mdChr[g_slcMode], mdChrX[g_slcMode], 455, 12, 0, 150, 150, 200);
    /* 板载 4 键的操作提示（访谈决定的键位）。字形只支持 0-9 A-Z . - +（其它字符走
     * 兜底字形 37 = 基线小横线），所以分隔符只用一个横线；ltSize8 时字高 19、字距 13.6，
     * 41 字符 = 558 px，居中 x=41；y=148 落在 logo(78..114) 与格子(162..) 之间。 */
    letter_string("WASD/STICK-SELECT  F/A-START  K/B-MODE  Q/START-EXIT", 33, 148, 8, 0, 190, 190, 230);
}

/* attractmanager.c: drawGameover（文字从上方滑入，配色一致） */
static void gameover_draw(void)
{
    int y = (g_goCnt < 128) ? (160 * g_goCnt / 128) : 160;
    letter_string("GAME OVER", 184, y, 20, 0, 180, 180, 220);
}

/* 开一局：原版 initGameState(stg) + initFoes/initBoss/initShip/initLasers/initFrags/initShots */
static void rr_begin_stage(int stg, int md)
{
    int pm = md;
#ifdef RR_SOA
    g_perf_mode = (md == 4);
    if (g_perf_mode) pm = 0;   /* 测试场景复用 NORMAL；档位跨重开保留 */
#endif
    score=0;
    g_actual_stage = stg; g_actual_mode = md;
    mode = pm;
    foe_init(); frag_init(); initShots();
    player_init(pm);
    lives = 2; gameOver = 0; shipUsed = 0;
    init_stage_state(stg);
#ifdef RR_SOA
    /* PERF: a normal boss stage. The boss's BML batteries are suppressed
       below; the element table supplies the barrage. The tier only selects
       the look (g_perf_look). */
    if (g_perf_mode) {
        if (g_perf_style < 0 || g_perf_style > 4) g_perf_style = 0;
        rr_perf_apply(g_perf_style);
    } else {
        rr_perf_apply(-1);   /* normal stage: no script override */
    }
#endif
    createBoss(stageSeed, stageRank, stg / SAME_RANK_STAGE_NUM);
#ifdef RR_SOA
    if (g_perf_mode) {
        /* Normal boss/stage/HUD, but no BulletML batteries: the element table
           below is the only barrage source. The boss is kept alive so the
           scene is a boss fight, not a test bench. */
        int j, k;
        for (j = 0; j < boss.patternNum; j++) {
            boss.topAttack[j].barrageType = NOT_EXIST_BARRAGE;
            for (k = 0; k < boss.batteryGroupNum; k++)
                boss.batteryGroup[k].attack[j].barrageType = NOT_EXIST_BARRAGE;
        }
        boss.shield = BOSS_SHIELD_MAX;
        boss.patternChangeShield = BOSS_SHIELD_MAX;
        elem_reset(); elem_set_target(1000); elem_set_pattern(0);
    }
#endif
}

/* 原版 attractmanager.c: initTitleStage(stg) —— 演示用的关卡；stg<0（模式格）按 0 处理 */
static void rr_title_demo(int stg)
{
    int s_ = (stg < 0 || stg >= STAGE_NUM) ? 0 : stg;
    g_actual_stage = s_; g_actual_mode = g_slcMode;
    mode = (g_slcMode == 4) ? 0 : g_slcMode;
    rr_printf("[rr] demo: mode %d stage %d foe_init\n", g_slcMode, s_);
    foe_init(); frag_init(); initShots();
    rr_printf("[rr] demo: player_init\n");
    player_init(mode);
    rr_printf("[rr] demo: init_stage_state\n");
    init_stage_state(s_);
    rr_printf("[rr] demo: createBoss\n");
    createBoss(stageSeed, stageRank, s_ / SAME_RANK_STAGE_NUM);
    rr_printf("[rr] demo: done\n");
    g_demoStg = s_;
}

/* 回标题 + 起演示：原版 initTitle（left = -1、演示关卡、只跑 boss/foes/background） */
static void rr_init_title(void)
{
    g_status = ST_TITLE;
    g_titleCnt = g_goCnt = g_clearCnt = 0;
    g_slcMode = RR_MODE;
    g_slcStg = RR_TITLE_DEFAULT_STAGE;      /* 默认选中密集关，演示也跑它 */
    lives = -1;
    rr_title_demo(g_slcStg);
}

#ifdef RR_GAME_CENTER
#include "rr_loop.inc"
#else
int rr_game_main(void)
{
    int tick, i;

    blit2_init();
#ifndef RR_BUILD_ID
#define RR_BUILD_ID "unversioned"
#endif
    rr_printf("[rr] app %s\n", RR_BUILD_ID);
    rr_printf("\n[rr] blit_dma_v2: %s\n", blit2_selftest() ? "ID FAIL" : "BLT2 ready");
    if (rr_assets_load() != 0) { rr_printf("[rr] assets FAIL\n"); return 1; }
    boss_barrage_table_board();
    rr_printf("[rr] bake bg cells\n");
    d2_bg_cells_bake(250, 200, 20, 100);
    for (i = 0; i < BG_PLANES; i++)
        g_bg_tiles[i] = d2_bg_tile_make(i == 0 ? NULL : g_bg[i].cell,
                                        g_bg[i].alpha, 250, 200, 20, 5, 7, 13);

    rr_printf("[rr] arena pools\n");
    foe_pools_init();
    rr_printf("[rr] foe tables\n");
    foe_init_tables();
    rr_printf("[rr] foe init\n");
    foe_init();
    rr_printf("[rr] frag/player init\n");
    frag_init();
    mode = RR_MODE;
    g_aim_use_player = 1;      /* 原版 foe.cc 的 getPlayerDeg：对着自机打 */
    player_init(mode);
    initShots();
    g_foe_ship_hit = player_foe_hit;
    baseSize[0] = Qd(4, 10); baseSize[1] = Qd(36, 100); baseSize[2] = Qd(3, 10);
    init_stage_state(RR_STAGE);
    rr_printf("[rr] title screen\n");
    title_grid_init();
    rr_init_title();                 /* 先起标题 + 演示（原版 initTitle） */
    rr_printf("[rr] stage %d mode %d seed %d barrage %d\n",
              RR_STAGE, mode, stageSeed, rr_barrage_count());

    {   /* CLINT 换算校准：拿 vsync 周期当尺子。实测 eng 段与引擎 cycles 完全吻合，
         * 说明 CLINT 与引擎同是 100 MHz（1 tick = 10 ns），下面的 /100 是对的。 */
        uint32_t c0 = blit2_hal_tick(), c1;
        int k;
        for (k = 0; k < 60; k++) blit2_wait_vsync();
        c1 = blit2_hal_tick();
        rr_printf("[rr] CAL: 60 vsync = %u ticks = %u us => %u us/vsync\n",
                  (unsigned)(c1 - c0), (unsigned)((c1 - c0) / 100u),
                  (unsigned)((c1 - c0) / 100u / 60u));
    }

    {   /* 启动时把"这一帧要画的缓冲"钉在**不是当前 front** 的那块上。
         * 应用中心菜单会先 present（scanout 的 enabled 因此已经=1、front=菜单那块），
         * 若它正好等于 g_back_fb，主循环里"别写正在扫的缓冲"那段自旋就永远出不来 ——
         * 板上表现就是"进游戏后画面冻住、串口一条统计都不出"。三块缓冲里始终有
         * 一块既不是 front 也不是 pending，所以这里一定能挑到。 */
        uint32_t cur = blit2_hal_read(SCANOUT_APB_BASE + 0x10u);
        int q;
        for (q = 0; q < 3; q++) if (blit2_fb(q) == cur) g_disp_fb = q;
        g_back_fb = g_disp_fb;
        for (q = 0; q < 3; q++) {
            g_back_fb = (g_back_fb + 1) % 3;
            if (blit2_fb(g_back_fb) != cur) break;
        }
        rr_printf("[rr] fb: front %d back %d\n", g_disp_fb, g_back_fb);
    }

#ifdef RR_BENCH
    {   /* 整数乘除基准：MULDIV_EXT 关着的话 div 可能是软件模拟（几千周期）*/
        volatile int va = 1234567, vb = 7, vr = 0;
        volatile int64_t wa = 123456789012345LL, wr = 0;
        uint32_t b0, b1, bi;
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) vr += va * vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH mul32: %u cycle/op\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) vr += va / vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH div32: %u cycle/op\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) wr += wa * (int64_t)vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH mul64: %u cycle/op\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) wr += wa / (int64_t)vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH div64: %u cycle/op\n", (unsigned)((b1 - b0) / 2000u / 10u));
        (void)vr; (void)wr;
    }
#endif

#ifdef RR_PERF_REPLAY
#ifdef RR_PERF_CONFIG
    int perf_ch,perf_dense;
    rr_printf("PERF_READY\n");
    do {perf_ch=rr_uart_getc();} while(perf_ch!='P');
    do {perf_ch=rr_uart_getc();} while(perf_ch<0);
    blit2_ext_features=(unsigned)perf_ch & blit2_hal_read(BLIT2_APB_BASE+0xa4u);
    blit2_hal_write(BLIT2_APB_BASE+0xa8u,blit2_ext_features);
    do {perf_dense=rr_uart_getc();} while(perf_dense<0);
#else
    int perf_dense=0;
#endif
    rr_begin_stage(RR_STAGE, RR_MODE);
    g_status = ST_INGAME;
#endif
#ifdef RR_BENCH_DRAW
    {   /* 每次调用的真实周期：分批跑，避免描述符环溢出（每批 200 条）*/
        uint32_t b0, b1; int bi, k;
        unsigned per = 200u;
        d2_begin_frame(blit2_fb(0));
        (void)k;
        /* d2_line：一条骨架线 */
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 5; bi++) {
            blit2.desc_count = 0;
            for (k = 0; k < (int)per; k++)
                d2_line_q(((320 + k) << 16), (240 << 16), 0, ((360 + k) << 16), (260 << 16), 0, 240);
        }
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH d2_line: %u cycle/call\n", (unsigned)((b1 - b0) / (per * 5u) / 10u));
        /* d2_square：翼板四边形（2 个三角）*/
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 5; bi++) {
            blit2.desc_count = 0;
            for (k = 0; k < (int)per; k++)
                d2_square_q(((300 + k) << 16), (200 << 16), 0, ((340 + k) << 16), (200 << 16), 0,
                            ((300 + k) << 16), (230 << 16), 0, ((340 + k) << 16), (230 << 16), 0);
        }
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH d2_square: %u cycle/call\n", (unsigned)((b1 - b0) / (per * 5u) / 10u));
        /* d2_star：端点光晕（emit_cell_ang 整数路径）*/
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 5; bi++) {
            blit2.desc_count = 0;
            for (k = 0; k < (int)per; k++)
                d2_star(0, 300.0f + k, 200.0f, 0.0f, 200, 200, 200, 0.3f);
        }
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH d2_star: %u cycle/call\n", (unsigned)((b1 - b0) / (per * 5u) / 10u));
        blit2.desc_count = 0;
        d2_begin_frame(blit2_fb(0));
    }
#endif
    /* CPU/引擎并行：双描述符环交替。第 N 帧的命令在引擎还在画第 N-1 帧时就建好，
     * 敲门铃只需要等引擎空闲（门铃必须 !busy），present 的是上一帧（它已经画完）。
     * 于是 CPU 的建命令时间被藏进引擎的执行时间里。 */
    uint32_t ring_done[2] = { 0u, 0u };   /* 每个环上一批画完后的 desc_done 目标 */
    uint32_t prv_clock = blit2_hal_tick(); /* subtract BEFORE scaling: handles 32-bit mtime wrap */
    uint32_t tps_tick0 = 0u, tps_us0 = prv_clock;
    uint32_t nwin = 0u;                          /* 窗口内已累计的渲染帧数 */
#ifndef RR_PERF_REPLAY
    uint32_t frame_times[32];  /* bounded raw samples, drained with existing async telemetry */
#endif
    int frame, nstep;
    tick = 0;                             /* 逻辑步计数从 0 起（原版 rr.c 的 int tick = 0） */
#if !defined(RR_PERF_REPLAY) && !defined(RR_BG_AUDIT)
    /* 诊断构建：阻塞式日志（异步环在等循环里没人抽干 -> STUCK/统计行会丢，
     * 卡死就变全静默）。1 行/32 帧的阻塞开销可忽略。 */
    rr_log_set_async(0);
#endif
#ifdef RR_BG_AUDIT
    int audit_move;
    int audit_ch;
    rr_printf("BG_READY\n");
    do { audit_ch=rr_uart_getc(); } while(audit_ch!='G');
    do { audit_ch=rr_uart_getc(); } while(audit_ch<0);
    blit2_hal_write(BLIT2_APB_BASE+0x94u,(unsigned)audit_ch);
    do { audit_ch=rr_uart_getc(); } while(audit_ch<0);
    blit2_hal_write(BLIT2_APB_BASE+0x9cu,(unsigned)audit_ch);
    do { audit_move=rr_uart_getc(); } while(audit_move<0);
    rr_printf("BG_BEGIN moving=%d features=%u burst=%u\n",audit_move,
        blit2_hal_read(BLIT2_APB_BASE+0x94u),blit2_hal_read(BLIT2_APB_BASE+0x9cu));
#endif
    for (frame = 0;; frame++) {
        /* 计时分段：upd 游戏更新 / build 命令生成 / sub 等引擎空闲+敲门铃 / pres present+vsync */
        uint32_t t0 = blit2_hal_tick(), ta, t1, t2, t3;
        int istep;
        /* ---- 输入（每渲染帧采一次，跟原版 rr.c 一样：一帧内的 N 个逻辑步看到同一份输入）----
         * 串口键收不到 key-up → 最后一次方向键后 10 个逻辑步自动松开（约 160 ms）；
         * 板载键有 key-up（低有效）→ **电平触发**，松手立刻停。板载键优先。 */
        int kdx, kdy;
        {
            static int udx, udy, kshoot = 1, kbtn = 0, kprev = 0, kbtn2 = 0, kprev2 = 0;
            static int kdir_tick = -1000;   /* 最后一次串口方向键的逻辑步号 */
            static uint32_t kr_last = 0;
            int ch, n, bdx = 0, bdy = 0;
            for (n = 0; n < 16; n++) {
                ch = rr_uart_getc();
                if (ch < 0) break;
                if (ch == 0x1b) { udx = udy = 0; continue; }
                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') { udx = -1; kdir_tick = tick; }
                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') { udx = 1; kdir_tick = tick; }
                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') { udy = -1; kdir_tick = tick; }
                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') { udy = 1; kdir_tick = tick; }
                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;
                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;
                else if (ch == 'm' || ch == 'M') kbtn2 = 1;
                else if (ch == '.') { udx = udy = 0; }
                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */
                else if (ch == 'k' || ch == 'K') g_kill_req = 1;   /* 爆炸压测：立刻打爆 boss */
            }
            if ((udx || udy) && (tick - kdir_tick) > 10) { udx = udy = 0; }
            /* ---- 板载 4 键。游戏内：KEY1=上 KEY2=左 KEY3=下 KEY4=右（电平，松手即停）；
             * 标题里单键菜单（边缘检测）：KEY3(下)=开始、KEY2/KEY4=选关∓1、KEY1=切模式 ---- */
            {
                uint32_t kr = rr_keys();
                uint32_t kr_edge = kr & ~kr_last;      /* 新按下的位 */
                kr_last = kr;
                if (g_status == ST_TITLE) {
                    if (kr_edge & 4u) g_in_btn = 1;               /* KEY3 下 = 开始 */
                    if (kr_edge & 1u) g_in_btn2 = 1;              /* KEY1 上 = 切模式 */
                    if (kr_edge & 2u) { g_menu_dx = -1; }         /* KEY2 左 = 关卡 -1 */
                    if (kr_edge & 8u) { g_menu_dx = 1; }          /* KEY4 右 = 关卡 +1 */
                } else {
                    if (kr & 1u) bdy = -1;          /* KEY1 上 */
                    if (kr & 2u) bdx = -1;          /* KEY2 左 */
                    if (kr & 4u) bdy = 1;           /* KEY3 下 */
                    if (kr & 8u) bdx = 1;           /* KEY4 右 */
                }
                if (kr_edge) rr_printf("[rr] keys %x\n", (unsigned)kr);   /* 按键沿打一行，核对接线 */
            }
            kdx = bdx ? bdx : udx;              /* 板载优先，其次串口 */
            kdy = bdy ? bdy : udy;
            player_set_input(kdx, kdy, kshoot);
            g_in_dx = kdx; g_in_dy = kdy;
            if (kbtn && !kprev) g_in_btn = 1; kprev = kbtn; kbtn = 0;
            if (kbtn2 && !kprev2) g_in_btn2 = 1; kprev2 = kbtn2; kbtn2 = 0;
        }
        /* ---- 原版 rr.c 主循环的时序：按**真实流逝时间**决定这一帧跑几个逻辑步 ----
         * frame = (now-prv)/16ms，至少 1 步；>5 步（迟到 >80 ms）截到 5 并重置基准。
         * 原文：if (frame<=0){frame=1; SDL_Delay(到下一拍); prv+=interval;}
         *       else if (frame>5){frame=5; prvTickCount=nowTick;}
         *       else prvTickCount += frame*interval;
         * 我们不会"早于 16 ms"（一帧 70+ ms），所以 frame<=0 分支只做基准回拉（没有可 Delay 的对象）。*/
        {
            uint32_t now_clock = blit2_hal_tick();
            uint32_t dt_us = (uint32_t)(now_clock - prv_clock) / 100u;
            int n = (int)(dt_us / 16000u);
            if (n <= 0) { n = 1; prv_clock = now_clock; }
            else if (n > 5) { n = 5; prv_clock = now_clock; }
            else prv_clock += (uint32_t)n * 1600000u;
            nstep = n;
        }
#ifdef RR_PERF_REPLAY
        nstep = 1;
        player_set_input(0, 0, 0);
        ship.invCnt = 1000;
        if (frame == 120 && !perf_dense) destroyBoss();
#endif
#ifdef RR_BG_AUDIT
        nstep = 1;
#endif
        for (istep = 0; istep < nstep; istep++, tick++) {
        g_sec_t = sec_clock();   /* 本逻辑步基准 */
        if (g_kill_req) { g_kill_req = 0; destroyBoss(); }
        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */
        switch (g_status) {
        case ST_TITLE:
            if (g_in_btn) {                       /* 原版 moveTitleMenu 的 PAD_BUTTON1 分支 */
                if (g_slcStg == QUIT_STAGE_NUM) {
                    rr_init_title();              /* 原版 quitLast：本移植里就重起演示 */
                } else if (g_slcStg < 0) {
                    g_slcMode = MODE_NUM + g_slcStg;   /* 选的是模式格：切模式 */
                    rr_title_demo(g_slcStg);
                } else {
                    rr_begin_stage(g_slcStg, g_slcMode);
                    g_status = ST_INGAME;
                }
            } else {
                /* 原版 moveTitleMenu：方向键在格子上移动（含模式格），换格重起演示 */
                int bs = g_slcStg;
                static int pdx, pdy;
                /* 板载键：KEY2/KEY4 = 关卡 ∓1（单键、不用组合） */
                if (g_menu_dx > 0) { g_slcStg++; if (g_slcStg >= QUIT_STAGE_NUM) g_slcStg = QUIT_STAGE_NUM; }
                else if (g_menu_dx < 0) { g_slcStg--; if (g_slcStg < 0) g_slcStg = 0; }
                g_menu_dx = 0;
                /* 串口方向键：保留原版格子导航 */
                if (g_in_dy > 0 && !pdy) {
                    if (g_slcStg < STAGE_NUM - SAME_RANK_STAGE_NUM) g_slcStg += SAME_RANK_STAGE_NUM;
                    else if (g_slcStg == QUIT_STAGE_NUM) g_slcStg = -MODE_NUM;
                    else g_slcStg = QUIT_STAGE_NUM;
                } else if (g_in_dy < 0 && !pdy) {
                    if (g_slcStg >= 0) g_slcStg -= SAME_RANK_STAGE_NUM;
                    else g_slcStg = QUIT_STAGE_NUM;
                } else if (g_in_dx > 0 && !pdx) {
                    if (g_slcStg >= 0) {
                        if ((g_slcStg % SAME_RANK_STAGE_NUM) < SAME_RANK_STAGE_NUM - 1 &&
                            g_slcStg != QUIT_STAGE_NUM) g_slcStg++;
                    } else if (g_slcStg < -1) g_slcStg++;
                } else if (g_in_dx < 0 && !pdx) {
                    if (g_slcStg >= 0) {
                        if ((g_slcStg % SAME_RANK_STAGE_NUM) > 0 && g_slcStg != QUIT_STAGE_NUM) g_slcStg--;
                    } else if (g_slcStg > -MODE_NUM) g_slcStg--;
                }
                pdx = g_in_dx; pdy = g_in_dy;
                if (g_slcStg != bs) { rr_title_demo(g_slcStg); g_titleCnt = 0; }
                if (g_in_btn2) {          /* 原版 PAD_BUTTON2：循环切模式 */
                    g_slcMode = (g_slcMode + 1) % MODE_NUM;
                    rr_title_demo(g_slcStg);
                    g_titleCnt = 0;
                }
            }
            g_titleCnt++;
            break;
        case ST_INGAME:
            if (gameOver) { g_status = ST_GAMEOVER; g_goCnt = 0; }
            else if (boss.state >= DESTROIED_END) { g_status = ST_CLEAR; g_clearCnt = 0; }
            break;
        case ST_GAMEOVER:
            if (g_goCnt > 900 || (g_goCnt > 128 && g_in_btn)) {
                rr_init_title();
                g_status = ST_TITLE;
            }
            g_goCnt++;
            break;
        case ST_CLEAR:
            if (g_clearCnt > 150 || (g_clearCnt > 60 && g_in_btn)) {
                rr_init_title();
                g_status = ST_TITLE;
            }
            g_clearCnt++;
            break;
        }
        /* 按键沿只给一个逻辑步用（原版 moveTitleMenu 的 mnp=0 同义）：
         * 否则确认一次后会每步都再确认，回到标题就立刻自动开局 */
        g_in_btn = 0; g_in_btn2 = 0;
        g_menu_dx = 0;
        /* 状态钩子要在 move 之前设好：foe_move_all 内部会调 g_foe_ship_hit 判自机碰撞 */
        g_shell_status = g_status;
        g_foe_ship_hit = (g_status == ST_INGAME) ? player_foe_hit : 0;   /* 演示/结算不判定碰撞 */
        /* 原版 move() 里每步都要跑的游戏更新（SECU(i) 记的是它**上面**那块的时间） */
        SECU(5);                       /* 5 = 状态机 + 准备 */
#ifdef RR_INVINCIBLE
        ship.invCnt = 1000;   /* 测试用：长期停留在游戏内（便于抓帧核对两侧）*/
#endif
        if (g_status == ST_INGAME || g_status == ST_CLEAR) {
            player_move(1);
            player_move_lasers();
            moveShots();
        }
        SECU(0);                       /* 0 = 自机 + 激光 + 自机弹 */
        moveBoss();
        SECU(1);                       /* 1 = boss（骨架/翼板/激光/状态机） */
        foe_move_all(tick);
        SECU(2);                       /* 2 = 弹幕 VM（foe）—— 密集时的大头候选 */
        frag_move();
        SECU(3);
#ifdef RR_BG_AUDIT
        if(audit_move) bg_move();
#else
        bg_move();
#endif
        SECU(4);
        SECU(6);                       /* 6 = 本步剩余（收尾） */
        }   /* 逻辑步循环结束（N 步 = 原版 frame 步） */
        if (frame >= 2) blit2_ring_wait(ring_done[frame & 1]);   /* 该环上一批必须先画完 */
        blit2_ring_select(frame & 1);
        if (g_shot_req) {                 /* 截图：冻住画面（不更新、不画、不翻页） */
            const uint8_t* fb;
            uint32_t hdr[3];
            rr_uart_write((const uint8_t*)"SHOTRAW1", 8);
            hdr[0] = (uint32_t)FB_W; hdr[1] = (uint32_t)FB_H; hdr[2] = 0xFFFFFFFFu;
            rr_uart_write((const uint8_t*)hdr, 12);
            fb = (const uint8_t*)(uintptr_t)blit2_fb(g_disp_fb);
            rr_uart_write(fb, (uint32_t)FB_W * (uint32_t)FB_H * 4u);
            rr_uart_write((const uint8_t*)"SHOTEND1", 8);
            rr_printf("[rr] shot sent (%ux%u)\n", (unsigned)FB_W, (unsigned)FB_H);
            g_shot_req = 0;
            continue;                     /* 本帧什么都不做，画面保持原样 */
        }
        ta = blit2_hal_tick();

        render_frame();
        t1 = blit2_hal_tick();
#ifndef RR_PERF_REPLAY
        if (tick < 2) rr_printf("[rr] frame %d cmds %d\n", tick, d2_cmd_count());
#endif
        // CPU built this ring while the previous frame rendered. Now hand the
        // completed frame to scanout before reusing a buffer. Fast frames must
        // never write the current scanout buffer or its pending replacement.
        if (frame > 0) {
            blit2_ring_wait(ring_done[(frame - 1) & 1]);
            while(blit2_present(blit2_fb(g_done_fb))!=0) {
                rr_printf("[rr] present retry fb=%x\n",blit2_fb(g_done_fb));
                rr_log_poll();
            }
        }
        {   /* 兜底：正常情况下这块自旋等一帧就出来；万一 front/pending 一直不让，
             * 就换到三块里既非 front 也非 pending 的那块，宁可少一帧也不能死等。 */
            uint32_t w0 = blit2_hal_tick();
            while (((blit2_hal_read(SCANOUT_APB_BASE + 4u) & 1u) &&
                    blit2_fb(g_back_fb) == blit2_hal_read(SCANOUT_APB_BASE + 0x10u)) ||
                   (blit2_sc_pending() && blit2_fb(g_back_fb) == blit2_hal_read(SCANOUT_APB_BASE + 8u))) {
                if ((uint32_t)(blit2_hal_tick() - w0) > 50000u) {      /* 5 ms 上限 */
                    uint32_t fr = blit2_hal_read(SCANOUT_APB_BASE + 0x10u);
                    uint32_t pd = blit2_hal_read(SCANOUT_APB_BASE + 8u);
                    int nb = g_back_fb, tr;
                    for (tr = 0; tr < 3; tr++) {
                        nb = (nb + 1) % 3;
                        if (blit2_fb(nb) != fr && !(blit2_sc_pending() && blit2_fb(nb) == pd)) break;
                    }
                    rr_printf("[rr] fb wait stuck: back %d -> %d front %x\n", g_back_fb, nb, fr);
                    g_back_fb = nb;
                    break;
                }
            }
        }
        blit2_ring_submit();               /* 等 idle 后敲门铃，不等画完 */
        ring_done[frame & 1] = blit2_ring_expect();
        if (blit2.last_error) {
            if ((frame & 31) == 0)
                rr_printf("[rr] engine error %u at tick %d (cmds %d)\n",
                          blit2.last_error, tick, d2_cmd_count());
        }
        t2 = blit2_hal_tick();
        /* 三缓冲：上一帧画完了就交（scanout 不忙才换页）-> 不等 vsync、也不撕裂 */
        {
            uint32_t current=blit2_hal_read(SCANOUT_APB_BASE+0x10u);
            for(i=0;i<3;i++) if(blit2_fb(i)==current) g_disp_fb=i;
        }
        t3 = blit2_hal_tick();
        g_done_fb = g_back_fb;
        g_back_fb = (g_back_fb + 1) % 3;
#ifdef RR_BG_AUDIT
        {
            uint32_t hash=2166136261u;
            volatile uint32_t* fb=(volatile uint32_t*)(uintptr_t)blit2_fb(g_done_fb);
            unsigned p,j;
            blit2_ring_wait(ring_done[frame & 1]);
            blit2_hal_barrier();
            for(j=0;j<FB_W*FB_H;j++) hash=(hash^fb[j])*16777619u;
            rr_printf("BG %u %u %x %u",(unsigned)frame,(unsigned)g_done_fb,hash,
                blit2_hal_read(SCANOUT_APB_BASE+0x18u));
            for(p=0;p<3;p++) {
                const uint32_t* d=d2_bg_audit_desc(p);
                for(j=10;j<16;j++) rr_printf(" %x",d[j]);
                rr_printf(" %x",*(volatile uint32_t*)(uintptr_t)d[1]);
            }
            rr_printf("\n");
            if(blit2_hal_read(SCANOUT_APB_BASE+0x34u)==0x56494432u) {
                uint32_t seq0=blit2_hal_read(SCANOUT_APB_BASE+0x30u), seq,seq2,base,sh;
                uint32_t scan_t0=blit2_hal_tick();
                if(blit2_present(blit2_fb(g_done_fb))!=0) { rr_printf("BG_SCAN_ERROR present\n"); for(;;){} }
                /* The retiring scan belongs to the OLD frame, even when its
                 * base equals this frame (initial FB0 or repeated present).
                 * Wait for present acknowledgement, then a whole fresh scan. */
                while(blit2_hal_read(SCANOUT_APB_BASE+0x04u)&2u) {
                    if((uint32_t)(blit2_hal_tick()-scan_t0)>20000000u) {
                        rr_printf("BG_SCAN_ERROR ack timeout\n"); for(;;){}
                    }
                }
                seq0=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                do {
                    seq=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                    base=blit2_hal_read(SCANOUT_APB_BASE+0x2cu);
                    sh=blit2_hal_read(SCANOUT_APB_BASE+0x28u);
                    seq2=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                    if((uint32_t)(blit2_hal_tick()-scan_t0)>20000000u) {
                        rr_printf("BG_SCAN_ERROR timeout\n"); for(;;){}
                    }
                } while(seq!=seq2 || seq==seq0 || base!=blit2_fb(g_done_fb));
                rr_printf("BG_SCAN %u %u %x %x %u\n",(unsigned)frame,seq,base,sh,
                    blit2_hal_read(SCANOUT_APB_BASE+0x18u));
            }
            if(frame==119) { rr_printf("BG_END\n"); for(;;) {} }
        }
#endif
#ifdef RR_PERF_REPLAY
        perf_rows[frame].upd = (ta-t0)/100u;
        perf_rows[frame].build = (t1-ta)/100u;
        perf_rows[frame].submit = (t2-t1)/100u;
        perf_rows[frame].total = (t3-t0)/100u;
        perf_rows[frame].cmds = d2_cmd_count();
        perf_rows[frame].frag = frag_alive();
#ifdef RR_PERF_ALL_HASH
        if (1) {
#else
        if (frame == 119 || frame == 160 || frame == 220) {
#endif
            uint32_t h = 2166136261u;
            volatile uint32_t* p = (volatile uint32_t*)(uintptr_t)blit2_fb(g_done_fb);
            blit2_ring_wait(ring_done[frame & 1]);
            blit2_hal_barrier();
            for (i=0; i<FB_W*FB_H; i++) h = (h ^ p[i]) * 16777619u;
            perf_rows[frame].crc = h;
#ifdef RR_PERF_ALL_HASH
            {
                uint32_t seq0,seq,seq2,base,sh;
                uint32_t tstart=blit2_hal_tick();
                if(blit2_hal_read(SCANOUT_APB_BASE+0x34u)!=0x56494432u ||
                   blit2_present(blit2_fb(g_done_fb))!=0) {
                    rr_printf("PERF_SCAN_ERROR capability/present\n");for(;;){}
                }
                while(blit2_sc_pending()) {
                    if((uint32_t)(blit2_hal_tick()-tstart)>20000000u) {
                        rr_printf("PERF_SCAN_ERROR ack\n");for(;;){}
                    }
                }
                seq0=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                do {
                    seq=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                    base=blit2_hal_read(SCANOUT_APB_BASE+0x2cu);
                    sh=blit2_hal_read(SCANOUT_APB_BASE+0x28u);
                    seq2=blit2_hal_read(SCANOUT_APB_BASE+0x30u);
                    if((uint32_t)(blit2_hal_tick()-tstart)>20000000u) {
                        rr_printf("PERF_SCAN_ERROR timeout\n");for(;;){}
                    }
                } while(seq!=seq2 || seq==seq0 || base!=blit2_fb(g_done_fb));
                rr_printf("PERF_SCAN %u %x %x %x %u\n",(unsigned)frame,base,h,sh,
                    blit2_hal_read(SCANOUT_APB_BASE+0x18u));
                if(sh!=h) {rr_printf("PERF_SCAN_ERROR pixels\n");for(;;){} }
            }
#endif
        }
        if (frame + 1 == PERF_FRAMES) {
            blit2_ring_wait(ring_done[frame & 1]);
            rr_printf("PERF_BEGIN stage=%d mode=%d frames=%d bg3=%u ext=%u dense=%u\n", g_actual_stage, g_actual_mode, PERF_FRAMES,blit2_ext_features&1u,blit2_ext_features,(unsigned)perf_dense);
            for (i=0; i<PERF_FRAMES; i++)
                rr_printf("PERF %u %u %u %u %u %u %u %x\n", (unsigned)i,
                    perf_rows[i].upd,perf_rows[i].build,perf_rows[i].submit,
                    perf_rows[i].total,perf_rows[i].cmds,perf_rows[i].frag,perf_rows[i].crc);
            rr_printf("PERF_END uf=%u err=%u hits=%u miss=%u skip=%u ar=%u aw=%u overlap=%u ownership=%u\n",
                blit2_hal_read(SCANOUT_APB_BASE+0x18u), blit2.last_error,
                blit2_hal_read(BLIT2_APB_BASE+0x80u), blit2_hal_read(BLIT2_APB_BASE+0x84u),
                blit2_hal_read(BLIT2_APB_BASE+0x88u), blit2_hal_read(BLIT2_APB_BASE+0x8cu),
                blit2_hal_read(BLIT2_APB_BASE+0x90u),blit2_hal_read(BLIT2_APB_BASE+0xb0u),
                blit2_hal_read(SCANOUT_APB_BASE+0x38u));
            for (;;) {}
        }
#else
        {   /* 每 32 帧一行；**慢帧（>100 ms）逐帧上报**，否则重载阶段几十秒才出一行，看着像死机 */
            uint32_t frame_us = (t3 - t0) / 100u;
            frame_times[nwin]=frame_us;
            nwin++;
        if ((frame & 31) == 0 || frame_us > 100000u) {
            uint32_t now_us2 = blit2_hal_tick();
            uint32_t rate = (uint32_t)(now_us2 - tps_us0) / 100u;
            unsigned tps = rate ? (unsigned)(((uint64_t)(uint32_t)(tick - tps_tick0) * 1000000u) / rate) : 0u;
            tps_tick0 = (uint32_t)tick; tps_us0 = now_us2;
            rr_printf("[rr] tick %d nf %d tps %u st %d lives %d ship(%d,%d) blt %d cmds %d bbox %u cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u fps %u logdrop %u\n",
                      tick, nstep, tps, g_status, lives,
                      (int)((float)ship.x / FIELD_SCREEN_RATIO * D2_PX),
                      (int)(-(float)ship.y / FIELD_SCREEN_RATIO * D2_PX),
                      foe_count_alive(),
                      d2_cmd_count(), (unsigned)d2_stats.px_bbox, (unsigned)blit2.est_cycles,
                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u),
                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u),
                      (unsigned)blit2_slow_ms,
                      (unsigned)blit2_hal_read(SCANOUT_APB_BASE + 0x18u),   /* scanout 欠载计数 */
                      (unsigned)blit2_hal_read(SCANOUT_APB_BASE + 0x14u),
                      rate ? (unsigned)((uint64_t)nwin*1000000u/rate) : 0u,
                      rr_log_dropped);  /* fps is render cadence; tps is logic steps */
            rr_printf("[rr] scene stage=%d mode=%d boss=%d ownership=%u\n",g_actual_stage,g_actual_mode,boss.state,
                blit2_hal_read(SCANOUT_APB_BASE+0x38u));
            rr_printf("[rr] frames_us %u",nwin);
            for(i=0;i<(int)nwin;i++) rr_printf(" %u",frame_times[i]);
            rr_printf("\n");
            /* build 段分节（累计 32 帧的均值）：0=清屏+背景 1=boss 2=激光 3=碎片 4=自机 5=弹 6=HUD */
            rr_printf("[rr]  N=%u calls/frame: emit_cell %u d2_square %u line %u box %u QD %u\n",
                      (unsigned)nwin,
                      (unsigned)(g_n_ec / nwin), (unsigned)(g_n_sq / nwin),
                      (unsigned)(g_n_line / nwin), (unsigned)(g_n_box / nwin),
                      (unsigned)(g_n_qd / nwin));
            g_n_ec = g_n_sq = g_n_line = g_n_box = 0; g_n_qd = 0;
            rr_printf("[rr]  sec us: bg %u boss %u laser %u frag %u ship %u bullet %u hud %u\n",
                      (unsigned)(g_sec[0] / (100u * nwin)), (unsigned)(g_sec[1] / (100u * nwin)),
                      (unsigned)(g_sec[2] / (100u * nwin)), (unsigned)(g_sec[3] / (100u * nwin)),
                      (unsigned)(g_sec[4] / (100u * nwin)), (unsigned)(g_sec[5] / (100u * nwin)),
                      (unsigned)(g_sec[6] / (100u * nwin)));
            rr_printf("[rr]  upd sec us: ship %u boss %u foe %u frag %u bg %u menu %u  (每帧, N=%u步/帧)\n",
                      (unsigned)(g_sec[8] / (100u * nwin)), (unsigned)(g_sec[9] / (100u * nwin)),
                      (unsigned)(g_sec[10] / (100u * nwin)), (unsigned)(g_sec[11] / (100u * nwin)),
                      (unsigned)(g_sec[12] / (100u * nwin)), (unsigned)(g_sec[13] / (100u * nwin)),
                      (unsigned)(g_sec[14] / (100u * nwin)));
#ifdef RR_BOSS_PROF
            rr_printf("[rr]  boss prof us/帧: wing %u 其余(线/星/core) %u\n",
                      (unsigned)(g_bp_wing / (100u * nwin)),
                      (unsigned)(g_bp_core / (100u * nwin)));
            g_bp_wing = g_bp_line = g_bp_star = g_bp_core = 0u;
#endif
#ifdef RR_FRAG_PROF
            rr_printf("[rr]  frag prof: fragdraw %u seg %u t_line %u us t_ec %u us\n",
                      (unsigned)(g_n_fragdraw / nwin), (unsigned)(g_n_seg / nwin),
                      (unsigned)(g_t_line / (100u * nwin)), (unsigned)(g_t_ec / (100u * nwin)));
            g_n_fragdraw = g_n_seg = g_t_line = g_t_ec = 0u;
#endif
#ifdef RR_BULLET_PROF
            rr_printf("[rr]  bullet prof us/帧: shape %u angmath %u push %u  (每颗 = 三者之和/弹数)\n",
                      (unsigned)(g_t_shape / (100u * nwin)), (unsigned)(g_t_angmath / (100u * nwin)),
                      (unsigned)(g_t_push / (100u * nwin)));
            g_t_shape = g_t_angmath = g_t_push = 0u;
#endif
#ifdef RR_WIDE_PROF
            rr_printf("[rr]  fixmath/帧: mul %u div %u u128div %u isqrt %u grad %u\n",
                      (unsigned)(g_rw_mul / nwin), (unsigned)(g_rw_div / nwin),
                      (unsigned)(g_rw_udiv / nwin), (unsigned)(g_rw_isqrt / nwin),
                      (unsigned)(g_rw_grad / nwin));
            g_rw_mul = g_rw_div = g_rw_udiv = g_rw_isqrt = g_rw_grad = 0u;
            rr_printf("[rr]  vm/帧: lin %u num %u impl %u ref %u\n",
                      (unsigned)(g_p_lin / nwin), (unsigned)(g_p_num / nwin),
                      (unsigned)(g_p_impl / nwin), (unsigned)(g_p_ref / nwin));
            g_p_lin = g_p_num = g_p_impl = g_p_ref = g_p_spd = g_p_dir = 0u;
#endif
            { int k; for (k = 0; k < 16; k++) g_sec[k] = 0; }
            nwin = 0u;
        }
        }
        rr_log_poll();
#endif /* RR_PERF_REPLAY */
    }
    return 0;
}
#endif /* RR_GAME_CENTER */
#else
int main(int argc, char** argv)
{
    const char* root = NULL;
    int frames = 0, startStage = 3, gmode = 0, stride = 1, quiet = 0, i, tick;
    int g_pc_kill_at = -1;
    const char* ppm_dir = NULL;
    char path[512];
    FILE* mf;
    int b;
    uint64_t tot_cmds = 0, tot_bbox = 0, tot_cycles = 0;
    int max_cmds = 0;

    {   /* 位置参数按"第几个"记，不能用 startStage==3 当哨兵：
         * 那样 `frame_sim <root> <frames> 3 0` 会把 mode 也写进 stage（实测踩过）。 */
        int npos = 0;
        for (i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--ppm-dir") == 0 && i + 1 < argc) ppm_dir = argv[++i];
            else if (strcmp(argv[i], "--stride") == 0 && i + 1 < argc) stride = atoi(argv[++i]);
            else if (strcmp(argv[i], "--quiet") == 0) quiet = 1;
            else {
                switch (npos++) {
                case 0: root = argv[i]; break;
                case 1: frames = atoi(argv[i]); break;
                case 2: startStage = atoi(argv[i]); break;
                case 3: gmode = atoi(argv[i]); break;
                default: break;
                }
            }
        }
    }
    if (!root || !frames) {
        fprintf(stderr, "usage: %s <barrage_root> <frames> [stage] [mode] "
                        "[--ppm-dir DIR] [--stride N] [--quiet]\n", argv[0]);
        return 2;
    }

    blit2_init();
    if (blit2_selftest() != 0) return 1;
    if (getenv("RR_BG_LINES")) g_bg_tiled = 0;   /* 调试：走原来的逐线背景（对拍用） */
    /* 描述符环放 DDR（板端就是"固件往 DDR 写描述符 + 敲 desc_count 门铃"） */
    blit2.desc_base = blit2_alloc(4096u * 80u);
    printf("# desc ring @ %08x (4096 cmds)\n", blit2.desc_base);
    d2_init("art2/atlas.bin", "art2/atlas_manifest.txt");
    d2_bg_cells_bake(250, 200, 20, 100);   /* line_bg0 的色/alpha */
    for (i = 0; i < BG_PLANES; i++)        /* 平铺背景：与板端同一路（wrap+不透明） */
        g_bg_tiles[i] = d2_bg_tile_make(i == 0 ? NULL : g_bg[i].cell,
                                        g_bg[i].alpha, 250, 200, 20, 5, 7, 13);

    snprintf(path, sizeof(path), "%s/manifest.txt", root);
    mf = fopen(path, "r");
    if (!mf) { fprintf(stderr, "missing %s\n", path); return 3; }
    for (b = 0; b < 6; b++) {
        int k = 0;
        char line[512];
        rewind(mf);
        while (fgets(line, sizeof(line), mf)) {
            char dmode[64], nm[256];
            int idx;
            if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            if (sscanf(line, "%63s %d %255s", dmode, &idx, nm) != 3) continue;
            if (strcmp(dmode, BARRAGE_DIR_NAME[b]) != 0) continue;
            if (k >= 64) break;
            snprintf(path, sizeof(path), "%s/%s/%s", root, BARRAGE_DIR_NAME[b], nm);
            { size_t L = strlen(path);
              if (L > 4 && strcmp(path + L - 4, ".xml") == 0) strcpy(path + L - 4, ".bml"); }
            g_barrage_idx[b][k] = foe_load_barrage(path);
            if (g_barrage_idx[b][k] < 0) { fprintf(stderr, "cannot load %s\n", path); return 3; }
            k++;
        }
        g_barrage_num[b] = k;
    }
    fclose(mf);

    foe_init_tables();
    foe_init();
    frag_init();
    mode = gmode;
    g_aim_use_player = 1;  /* 与板端口径一致：瞄准自机 */
    player_init(mode);
    initShots();
    g_foe_ship_hit = shots_foe_hit;
    { baseSize[0] = Qd(4, 10); baseSize[1] = Qd(36, 100); baseSize[2] = Qd(3, 10); }
    init_stage_state(startStage);
    createBoss(stageSeed, stageRank, startStage / SAME_RANK_STAGE_NUM);

    printf("# frame_sim: game logic unchanged; rendering via blit_dma_v2 model\n");
    printf("# stage=%d mode=%d seed=%d rank=%.3f  fb=%dx%d stride=%d\n",
           startStage, mode, stageSeed, (double)stageRank / 281474976710656.0,
           FB_W, FB_H, FB_STRIDE);
    printf("# tick blt frag fragcall emc cmds_affine cmds_rect bbox_px est_cycles cum_cmds\n");

    {   /* PC 专用：RR_KILL_AT=<tick> 在该帧把 boss 打爆（复现板端的爆炸慢帧路径）*/
        const char* ka = getenv("RR_KILL_AT");
        g_pc_kill_at = ka ? atoi(ka) : -1;
    }
    for (tick = 0; tick < frames; tick++) {
        if (tick == g_pc_kill_at) destroyBoss();
        player_move(1);
        moveBoss();
        player_move_lasers();
        moveShots();
        foe_move_all(tick);
        frag_move();
        bg_move();

        if (getenv("RR_BOSS_TRACE") && (tick % 60) == 0)
            fprintf(stderr, "[boss] tick %d state %d x %d y %d -> screen (%.0f, %.0f) invY %.0f\n",
                    tick, boss.state, boss.x, boss.y,
                    320.0 + (float)boss.x / FIELD_SCREEN_RATIO * D2_PX,
                    240.0 - (float)boss.y / FIELD_SCREEN_RATIO * D2_PX,
                    (float)boss.y / FIELD_SCREEN_RATIO);
        blit2_stats_reset();
        d2_stats_reset();
        g_n_fragcall = 0; g_n_ec = 0; g_b_det = g_b_clip = g_b_nan = g_b_big = 0;
        render_frame();
        {
            int n = d2_end_frame();
            if (n < 0) { fprintf(stderr, "engine error %u at tick %d\n", blit2.last_error, tick); return 4; }
        }
        /* 双缓冲：这一帧画在 FB(g_back_fb)，写完翻到另一个；g_last_fb 记录刚画完的 */
        g_last_fb = g_back_fb;
        g_back_fb ^= 1;
        tot_cmds += (uint64_t)d2_stats.cmds;
        tot_bbox += (uint64_t)d2_stats.px_bbox;
        tot_cycles += blit2.est_cycles;
        if (d2_stats.cmds > max_cmds) max_cmds = d2_stats.cmds;

        if (tick % stride == 0) {
            if (!quiet)
                printf("%6d %5d %5d %8u %5u %8d %8d %9ld %12llu %10llu  bail %u/%u/%u/%u\n",
                       tick, foe_count_alive(), frag_alive(), (unsigned)g_n_fragcall, (unsigned)g_n_ec,
                       d2_stats.cmds_affine, d2_stats.cmds_rect, d2_stats.px_bbox,
                       (unsigned long long)blit2.est_cycles, (unsigned long long)tot_cmds,
                       (unsigned)g_b_det, (unsigned)g_b_clip, (unsigned)g_b_nan, (unsigned)g_b_big);
            if (ppm_dir) {
                snprintf(path, sizeof(path), "%s/frame_%04d.ppm", ppm_dir, tick);
                write_ppm(path);
            }
        }
    }
    printf("# build 分节 us/帧: bg %.0f boss %.0f laser %.0f frag %.0f ship %.0f bullet %.0f hud %.0f\n",
           g_sec_us[0] / frames, g_sec_us[1] / frames, g_sec_us[2] / frames,
           g_sec_us[3] / frames, g_sec_us[4] / frames, g_sec_us[5] / frames,
           g_sec_us[6] / frames);
    printf("# ---- 汇总 ----\n");
    printf("# 帧数 %d  平均命令/帧 %.1f  峰值命令/帧 %d\n",
           frames, (double)tot_cmds / frames, max_cmds);
    printf("# 平均包围盒像素/帧 %.0f  平均 est_cycles/帧 %.0f  (16.6ms@100MHz = 1,660,000 cycles)\n",
           (double)tot_bbox / frames, (double)tot_cycles / frames);
    printf("# 每帧命令预算：描述符 80B -> 峰值 %.1f KiB/帧\n", max_cmds * 80.0 / 1024.0);
    printf("# mode=%d 自机弹生成 %d 颗（IKA/GW 专用）\n", mode, shots_added);
    return 0;
}
#endif /* RR_BOARD */
