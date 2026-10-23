/* draw2_sim.h — rRootage 的绘制层（screen.c / background.c）落到我们的引擎命令。
 *
 * 这是"把他们的渲染引擎移植到我们的引擎系统"的落点：几何语义、调用顺序、混合模式
 * 都按 screen.c / background.c 的原函数，**改动只在输出端** —— 原来 glBegin/glVertex
 * 直接画，现在改成往 blit_dma_v2 的描述符队列里压命令（op7 affine 贴图集 cell、
 * op5 add 混合、op1 solid 填色）。
 *
 * 坐标约定与 screen.c 一致：传进来的 (x,y,z) 是世界单位、y 向上；内部做
 *   m = 15/(15-z)（gluPerspective(45)+zoom=15 的透视放大），
 *   sx = 320 + x*PX*m , sy = 240 - y*PX*m
 * 与 tools/render_sim.py（Python 合成器）完全同式，便于两条路径逐像素对拍。
 */
#ifndef DRAW2_SIM_H
#define DRAW2_SIM_H

#include <stdint.h>
#include "blit2_sim.h"

#define D2_PX 38.6274f
/* D2_PX in s16.16. Compile-time constant: the line path divides by it instead
   of calling libgcc's __divdi3. */
#define D2_PX_FIX ((int32_t)(D2_PX * 65536.0f))
const uint32_t* d2_bg_audit_desc(unsigned plane);
void d2_bg_collect(int enable);
void d2_bg3_submit(void);
void d2_bg3_set_field_only(int on);   /* 1 = 只写场地（外侧是静态底色，省整屏纯写） */
void d2_set_clip_x(int x0, int x1);   /* 绘制裁剪范围，必须与 bg3 的重画范围一致 */

/* atlas cell（从 art2/atlas.bin 载入，像素拷进 DDR） */
typedef struct {
    char     name[40];
    uint32_t addr;      /* DDR 里的连续像素（stride = w*4） */
    int      w, h, ax, ay;
    float    nominal;
    int32_t  inv_nom;   /* Q16：65536/nominal，逐颗缩放走整数乘（去浮点） */
} D2Cell;

void d2_init(const char* atlas_bin, const char* atlas_manifest);
#ifdef RR_BOARD
/* 板端：cells 是 RrAtlasCell 表（atlas_table.h），像素已在 ddr_base 处 */
void d2_init_mem(const void* cells, int n, uint32_t ddr_base);
#endif
const D2Cell* d2_cell(const char* name);

/* 帧边界：清描述符队列 -> 画 -> 门铃（一次性交给引擎执行） */
void d2_begin_frame(uint32_t fb_base);
void d2_clear(int r, int g, int b);   /* 原版 glClear：整屏一条 SOLID（PC/工具用）*/
void d2_set_clear_color(int r, int g, int b);   /* 只设底色不发命令（板端走背景整屏覆盖）*/
void d2_bg_cells_bake(int r, int g, int b, int a);   /* 预烘轴对齐背景线 cell */
int  d2_bg_line_axis(float x1, float y1, float x2, float y2, int r, int g, int b, int a);
/* 烘平铺背景 tile；cellname!=NULL 取图集 cell 的线色/alpha，否则用 (lr,lg,lb) 与 a */
/* 每帧各绘制路径的调用次数（板端性能诊断用；d2_begin_frame 清零） */
extern uint32_t g_n_ec, g_n_sq, g_n_line, g_n_box;
extern uint32_t g_n_fragcall;
extern uint32_t g_b_det, g_b_clip, g_b_nan, g_b_big;
uint32_t d2_bg_tile_make(const char* cellname, int a, int lr, int lg, int lb,
                         int cr, int cg, int cb);
void d2_bg_plane_tile_q(uint32_t tile, int ang, int32_t phxq, int32_t phyq,
                        int32_t cellwq, int32_t cellhq, int x0, int y0, int w, int h,
                        uint32_t key);
uint32_t d2_clear_color(void);
int  d2_end_frame(void);          /* 返回执行的命令条数，-1 = 引擎报错 */
int  d2_cmd_count(void);
uint32_t d2_fb_base(void);

/* ---- 与 screen.c 对应的绘制原语 ---- */

/* Opt-in per-edge projections, valid only during the current edge draw. */
#if defined(RR_BOSS_PROJECT_FAST) && RR_BOSS_PROJECT_FAST
typedef struct { int32_t sx1, sy1, sx2, sy2; } D2BossEdge;
/* xyz: two world endpoints; emits the line before any wing triangles. */
void d2_boss_edge_q(D2BossEdge* edge, const int32_t xyz[6], int alpha);
/* corners: two offset world vertices; base vertices are endpoint 2, then 1. */
void d2_boss_square_q(const D2BossEdge* edge, const int32_t corners[6]);
#endif

/* s16.16 世界坐标版（无浮点）：boss 线框/方块走这条 */
void d2_line_q(int32_t x1q, int32_t y1q, int32_t z1q, int32_t x2q, int32_t y2q, int32_t z2q, int a);
void d2_line_part_q(int32_t x1q, int32_t y1q, int32_t z1q, int32_t x2q, int32_t y2q, int32_t z2q, int a, int len);
void d2_square_q(int32_t x1q, int32_t y1q, int32_t z1q, int32_t x2q, int32_t y2q, int32_t z2q,
                 int32_t x3q, int32_t y3q, int32_t z3q, int32_t x4q, int32_t y4q, int32_t z4q);


void d2_star_q(int f, int32_t wxq, int32_t wyq, int32_t wzq, int alpha, int32_t sizeq);
void d2_core_q(int32_t wxq, int32_t wyq, int cnt, int r, int g, int b);
void d2_shape_q(int32_t wxq, int32_t wyq, int32_t sizeq, int d, int cnt, int type, int colorIdx);

void d2_laser_q(int32_t x, int32_t y, int32_t width, int32_t height,
              int c0, int c1, int c2, int c3, int cnt, int t);
void d2_ship_shape_q(int32_t x, int32_t y, int deg256, int inv);
void d2_shot_q(int32_t wxq, int32_t wyq, int ang, int color, int32_t hq);
void d2_frag_q(int32_t wxq, int32_t wyq, int32_t wzq, int32_t wq, int a,
               int d1, int d2, int cp, int cidx);
void d2_box_q(int32_t x, int32_t y, int32_t width, int32_t height, int r, int g, int b);
void d2_box_i(int x, int y, int half_w, int half_h, int r, int g, int b);  /* 整数版：无浮点 */

/* Board build: HUD/letter solid rects are queued by d2_box and painted by the
   CPU after the engine drains (see draw2_sim.c). Must be called once at the end
   of every rendered frame, after the last d2_box. */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
void d2_flush_boxes(void);
#endif
void d2_title_logo(int x0, int y0, int x1, int y1);   /* 标题 logo（原版 drawTitleBoard） */
void d2_bg_line(float x1, float y1, float x2, float y2, const char* cell, int r, int g, int b, int a);

/* 统计（给预算报告用） */
typedef struct {
    int cmds, cmds_affine, cmds_rect;
    long px_bbox;                 /* 所有 affine 命令的包围盒像素和 */
} D2Stats;
extern D2Stats d2_stats;
void d2_stats_reset(void);

#endif /* DRAW2_SIM_H */
