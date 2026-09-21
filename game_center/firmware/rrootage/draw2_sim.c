/* draw2_sim.c — screen.c / background.c 的绘制 → blit_dma_v2 命令（见 draw2_sim.h）。
 *
 * 命令构造的对应关系（与 tools/render_sim.py 的 Python 合成器同式，便于对拍）：
 *   线      -> op7 贴 line_unit（1px 宽、1 世界单位长的 cell），M = [perp | dir*k]
 *   四边形  -> op7 贴 tri_unit 两次（仿射把三角形精确映射成三角形，填充无误差）
 *   星/烟   -> op7 贴 star_big / smoke_big，scale/alpha 按 diffuse 公式，混合用 ADD
 *   环/核心 -> op7 贴 ring_t*_dmg / core_dmg
 *   子弹    -> op7 贴 bullet_t{shape}_c{color}；旋转源按 drawShape 的弹型分支
 *   激光    -> op7 贴 laser_t{t}_h{色相}
 *   自机    -> op7 贴 ship_r{相位} / ship_inv；破片 -> 预烘的彩色线段 cell
 *   UI 框   -> op1 SOLID 矩形
 *
 * 已知的两处"照抄既有实现"的近似（不是本轮引入，保留以便 A/B 对拍）：
 *   1. bake 出来的 cell 是 40px/世界单位，而 PX=38.6274 —— 线长与三角会有约 3.5% 富余；
 *      Python 合成器同样如此（k = L/PX 与 40px cell 的组合），这里保持一致。
 *   2. 引擎的 affine 用 floor(u) 取源像素（RTL 行为），而合成器用 round(u)：
 *      这里在 u/v 上补 +0.5，使 floor(u+0.5) == round(u)（采样约定，见贴图偏移）。
 */
#include "draw2_sim.h"
#include "rr_wide.h"      /* rr_isqrt64：线段长度用整数开方 */
#ifdef RR_BOARD
#include "atlas_table.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

int sctbl_shared(int i);      /* foe_sim.c 提供（degutil 的 sctbl） */

#define D2_MAX_CELLS 160
static D2Cell g_cells[D2_MAX_CELLS];
static int    g_ncells = 0;
static uint32_t g_fb = 0;
static int    g_cmds = 0;
static void push_cmd(const uint32_t d[20]);

D2Stats d2_stats;
uint32_t g_nopush_cmds;
int rr_diag_nopush;            /* runtime ablation, see rr_board.h */
/* Diagnostics: CLINT ticks inside blit2_desc_write (matrix adaptation + ring
   stores + cache publish + ring back-pressure). 1 = measure, 0 = release. */
int rr_diag_prof;
uint32_t g_t_submit;
/* 'o': force one segment per line (fewer, larger descriptors). */
int rr_diag_nosplit;
/* Per-frame A/B driver, written by rr_port.c each frame. */
int rr_diag_mode;

/* 预烘的碎片线段（白线 × fragColors[cp]） */
static int g_frag_cell[8][2];      /* [cp][cidx] -> cells 下标，-1 = 无 */

/* ---------------- atlas 载入 ---------------- */
#pragma pack(push, 1)
typedef struct { char name[40]; int32_t x, y, w, h, ax, ay; float nominal; } AtlasEntry;
#pragma pack(pop)

static void die(const char* msg) { fprintf(stderr, "[draw2] %s\n", msg); exit(1); }

/* ---------------- 热路径的两个表（板端 RV32 软浮点下的关键优化） ----------------
 * 每帧几百个精灵，原来每个都要：
 *   ① snprintf("bullet_t%d_c%d", ...) 拼名字（newlib 格式化，很贵）
 *   ② d2_cell() 线性 strcmp 85 个 cell
 *   ③ cosf/sinf（RV32 无 FPU，走软件三角函数）
 * 实测这三个加起来让"命令生成"段比引擎执行还慢 3 倍。
 * 这里改成：启动时按名字建一次 cell 指针表；角度本来就只有 1024 档，直接建 sin/cos 表。 */
static const D2Cell* g_bullet_c[8][4];
static const D2Cell* g_ring_c[4][2];
static const D2Cell* g_laser_c[3][8];
static const D2Cell* g_ship_c[4];
static const D2Cell* g_frag_c[8][2];   /* 索引 = cp（0/2/4 三对预烘；其余为 NULL） */
static const D2Cell* g_shot_c[3];
static const D2Cell* g_core_c[2];      /* [0]=core [1]=core_dmg */
static const D2Cell* g_star_c[2];      /* [0]=smoke_big [1]=star_big */
static const D2Cell* g_tri_c;
static const D2Cell* g_line_c;
static const D2Cell* g_ship_inv_c;

static int32_t g_inv_dpx;   /* (1/D2_PX) 的 s16.16，d2_cache_cells 里算 */

/* 绘制裁剪范围：BG3 每帧只重画 [cli0, cli1)，所以任何画出去的东西都必须落在这段里，
 * 否则会永久留在屏上（实测：弹幕会溢出场地 83px，两侧就堆积了）。
 * 只在游戏内生效，边带 32px 覆盖 HUD 溢出。 */
int g_cli0 = 0, g_cli1 = FB_W;
void d2_set_clip_x(int x0, int x1) { g_cli0 = x0; g_cli1 = x1; }
/* 游戏用的角度单位是 1024 一圈（与 degutil 的 sctbl 一致） */
static float g_cos1024[1024], g_sin1024[1024];
/* 同一张表的 s16.16 整数版：热路径用它做整数矩阵运算（RV32 上每个软浮点
 * 库调用约 2k 周期，整数只有几条指令）。 */
static int32_t g_cosq[1024], g_sinq[1024];
static inline int32_t mul16(int32_t x, int32_t y) { return (int32_t)(((int64_t)x * y) >> 16); }
/* 性能诊断计数器（每帧清一次） */
uint32_t g_n_ec, g_n_sq, g_n_line, g_n_box;
#ifdef RR_BULLET_PROF
/* 子弹绘制归因（CLINT tick = 10ns；每帧清一次） */
uint32_t g_t_shape, g_t_angmath, g_t_push;
static inline uint32_t d2_tick(void) { return blit2_hal_tick(); }
#else
static inline uint32_t d2_tick(void) { return 0u; }
#endif
#ifdef RR_FRAG_PROF
extern uint32_t g_n_fragdraw, g_n_seg, g_t_line, g_t_ec;
#endif

static void d2_cache_cells(void)
{
    char nm[32];
    int i, t, ci;
    for (t = 0; t < 8; t++)
        for (ci = 0; ci < 4; ci++) {
            snprintf(nm, sizeof(nm), "bullet_t%d_c%d", t, ci);
            g_bullet_c[t][ci] = d2_cell(nm);
        }
    for (i = 0; i < 4; i++) {
        snprintf(nm, sizeof(nm), "ring_t%d", i);      g_ring_c[i][0] = d2_cell(nm);
        snprintf(nm, sizeof(nm), "ring_t%d_dmg", i);  g_ring_c[i][1] = d2_cell(nm);
    }
    for (t = 0; t < 3; t++)
        for (i = 0; i < 8; i++) {
            snprintf(nm, sizeof(nm), "laser_t%d_h%d", t, i);
            g_laser_c[t][i] = d2_cell(nm);
        }
    for (i = 0; i < 4; i++) { snprintf(nm, sizeof(nm), "ship_r%d", i); g_ship_c[i] = d2_cell(nm); }
    for (t = 0; t < 8; t++)
        for (ci = 0; ci < 2; ci++) {
            snprintf(nm, sizeof(nm), "frag_cp%d_%d", t, ci);
            g_frag_c[t][ci] = d2_cell(nm);
        }
    for (i = 0; i < 3; i++) { snprintf(nm, sizeof(nm), "shot_c%d", i); g_shot_c[i] = d2_cell(nm); }
    g_core_c[0] = d2_cell("core");      g_core_c[1] = d2_cell("core_dmg");
    g_star_c[0] = d2_cell("smoke_big"); g_star_c[1] = d2_cell("star_big");
    g_tri_c = d2_cell("tri_unit");
    g_line_c = d2_cell("line_unit");
    g_ship_inv_c = d2_cell("ship_inv");
    g_inv_dpx = (int32_t)(65536.0f / D2_PX + 0.5f);   /* (1/D2_PX) 的 s16.16 */
    for (i = 0; i < 1024; i++) {           /* 一次性开销，之后热路径不再碰三角函数 */
        double a = (double)i * 6.283185307179586476925286766559 / 1024.0;
        double cv = cos(a), sv = sin(a);
        g_cos1024[i] = (float)cv;
        g_sin1024[i] = (float)sv;
        g_cosq[i] = (int32_t)(cv * 65536.0 + (cv < 0 ? -0.5 : 0.5));
        g_sinq[i] = (int32_t)(sv * 65536.0 + (sv < 0 ? -0.5 : 0.5));
    }
}

/* 生成一条 1px 宽、1 单位长（40px）的实色线 cell，颜色 (r,g,b)，alpha=255 */
static int make_line_cell(const char* name, const uint8_t* src_line, int w, int h,
                          int r, int g, int b, uint32_t* out_addr)
{
    uint32_t addr = blit2_alloc((uint32_t)w * h * 4);
    uint8_t* d = blit2_ddr() + (addr - DDR_BASE);
    int i, n = w * h;
    for (i = 0; i < n; i++) {
        uint8_t a = src_line[i * 4 + 3];
        uint8_t lum = src_line[i * 4 + 0];          /* 线 cell 是白色，取 R 通道作亮度 */
        d[i * 4 + 0] = (uint8_t)((uint32_t)lum * b / 255u);
        d[i * 4 + 1] = (uint8_t)((uint32_t)lum * g / 255u);
        d[i * 4 + 2] = (uint8_t)((uint32_t)lum * r / 255u);   /* DDR 是 BGRA 字节序 */
        d[i * 4 + 3] = a;
    }
    if (g_ncells < D2_MAX_CELLS) {
        D2Cell* c = &g_cells[g_ncells];
        snprintf(c->name, sizeof(c->name), "%s", name);
        c->addr = addr; c->w = w; c->h = h; c->ax = 0; c->ay = 0;
        c->nominal = 1.0f;
        *out_addr = addr;
        return g_ncells++;
    }
    return -1;
}

/* 载入 cell 表之后的收尾：预烘碎片线段 cell（frag.c 的 fragColors 两色交替） */
static void d2_cells_finish(void)
{
    int i;
    const int N = g_ncells;
    /* 预烘碎片用的彩色线段（对应 frag.c 的 fragColors[cp] 两色交替） */
    {
        const int* lu = NULL;
        int lu_i = -1;
        for (i = 0; i < N; i++) if (strcmp(g_cells[i].name, "line_unit") == 0) { lu_i = (int)i; break; }
        if (lu_i >= 0) {
            int cps[3] = { 0, 2, 4 };
            int k, ci;
            static const int fragCols[8][3] = {
                { 100, 255, 100 }, { 240, 240, 240 },
                { 240, 240, 120 }, { 255, 255, 255 },
                { 128, 128, 128 }, { 255, 255, 255 },
                { 100, 100, 255 }, { 220, 220, 200 },
            };
            for (k = 0; k < 8; k++) { g_frag_cell[k][0] = g_frag_cell[k][1] = -1; }
            for (k = 0; k < 3; k++) {
                for (ci = 0; ci < 2; ci++) {
                    char nm[48];
                    uint32_t a;
                    snprintf(nm, sizeof(nm), "frag_cp%d_%d", cps[k], ci);
                    if (make_line_cell(nm, blit2_ddr() + (g_cells[lu_i].addr - DDR_BASE),
                                       g_cells[lu_i].w, g_cells[lu_i].h,
                                       fragCols[cps[k] + ci][0], fragCols[cps[k] + ci][1],
                                       fragCols[cps[k] + ci][2], &a) >= 0)
                        g_frag_cell[cps[k]][ci] = g_ncells - 1;
                }
            }
        }
        (void)lu;
    }
    d2_cache_cells();      /* cell 指针表 + 1024 角度表（必须在所有 cell 建好之后） */
    printf("[draw2] atlas: %d cells, DDR used %.1f KiB\n", N,
           (double)(blit2_alloc(0) - DDR_BASE) / 1024.0);
}

#ifdef RR_BOARD
/* 板端：图集已按 DDR 布局预烘（tools/bake_board_assets.py），只需登记 cell 表 */
void d2_init_mem(const void* cells, int n, uint32_t ddr_base)
{
    const RrAtlasCell* tab = (const RrAtlasCell*)cells;
    int i;
    if (n > D2_MAX_CELLS) n = D2_MAX_CELLS;
    for (i = 0; i < n; i++) {
        snprintf(g_cells[i].name, sizeof(g_cells[i].name), "%s", tab[i].name);
        g_cells[i].addr = ddr_base + tab[i].off;
        g_cells[i].w = tab[i].w; g_cells[i].h = tab[i].h;
        g_cells[i].ax = tab[i].ax; g_cells[i].ay = tab[i].ay;
        g_cells[i].nominal = tab[i].nominal;
    }
    g_ncells = n;
    d2_cells_finish();
}
#endif /* !RR_BOARD */

void d2_init(const char* atlas_bin, const char* atlas_manifest)
{
    FILE* f = fopen(atlas_bin, "rb");
    uint32_t magic, W, H, N;
    AtlasEntry* ent;
    uint8_t* sheet;
    uint32_t i;
    (void)atlas_manifest;
    if (!f) die("cannot open atlas.bin");
    if (fread(&magic, 4, 1, f) != 1 || fread(&W, 4, 1, f) != 1
        || fread(&H, 4, 1, f) != 1 || fread(&N, 4, 1, f) != 1) die("bad atlas header");
    if (magic != 0x32525241u) die("bad atlas magic");
    if (N > D2_MAX_CELLS) die("too many cells");
    ent = (AtlasEntry*)malloc(sizeof(AtlasEntry) * N);
    if (fread(ent, sizeof(AtlasEntry), N, f) != N) die("short entry table");
    sheet = (uint8_t*)malloc((size_t)W * H * 4);
    if (fread(sheet, 4, (size_t)W * H, f) != (size_t)W * H) die("short sheet");
    fclose(f);

    for (i = 0; i < N; i++) {
        int x = ent[i].x, y = ent[i].y, w = ent[i].w, h = ent[i].h;
        uint32_t addr = blit2_alloc((uint32_t)w * h * 4);
        uint8_t* d = blit2_ddr() + (addr - DDR_BASE);
        int row, col;
        for (row = 0; row < h; row++)
            for (col = 0; col < w; col++) {
                const uint8_t* s = sheet + ((size_t)(y + row) * W + (x + col)) * 4;
                memcpy(d + ((size_t)row * w + col) * 4, s, 4);   /* BGRA 原样 */
            }
        /* 引擎约束（RTL dims_aff_ok）：sw,sh<=64 且 sw*sh<=4096。
         * 超限的 cell（实测只有 star_big 74x73 与 title 120x36）在这里做面积平均降采样，
         * nominal 保持不变 —— 屏幕上的尺寸不变，只是软贴图的纹理分辨率降一点。 */
        if (w > 64 || h > 64 || (long)w * h > 4096) {
            float sc = 1.0f;
            int nw, nh, sx2, sy2;
            uint32_t naddr;
            uint8_t* nd;
            if (w > 64) sc = 64.0f / w;
            if ((float)h * sc > 64.0f) sc = 64.0f / h;
            if ((float)w * h * sc * sc > 4096.0f) sc = sqrtf(4096.0f / ((float)w * h));
            nw = (int)(w * sc); if (nw < 1) nw = 1;
            nh = (int)(h * sc); if (nh < 1) nh = 1;
            naddr = blit2_alloc((uint32_t)nw * nh * 4);
            nd = blit2_ddr() + (naddr - DDR_BASE);
            for (sy2 = 0; sy2 < nh; sy2++)
                for (sx2 = 0; sx2 < nw; sx2++) {
                    int x0 = sx2 * w / nw, x1 = (sx2 + 1) * w / nw;
                    int y0 = sy2 * h / nh, y1 = (sy2 + 1) * h / nh;
                    int ax, ay, n = 0, acc[4] = {0,0,0,0};
                    for (ay = y0; ay < y1; ay++)
                        for (ax = x0; ax < x1; ax++) {
                            const uint8_t* s2 = d + ((size_t)ay * w + ax) * 4;
                            acc[0] += s2[0]; acc[1] += s2[1]; acc[2] += s2[2]; acc[3] += s2[3];
                            n++;
                        }
                    {   uint8_t* o = nd + ((size_t)sy2 * nw + sx2) * 4;
                        if (!n) n = 1;
                        o[0] = (uint8_t)(acc[0]/n); o[1] = (uint8_t)(acc[1]/n);
                        o[2] = (uint8_t)(acc[2]/n); o[3] = (uint8_t)(acc[3]/n);
                    }
                }
            printf("[draw2] cell %s %dx%d -> %dx%d (affine limit)\n", ent[i].name, w, h, nw, nh);
            addr = naddr; w = nw; h = nh;
            /* anchor 按同一比例缩放 */
            ent[i].ax = (int)(ent[i].ax * sc); ent[i].ay = (int)(ent[i].ay * sc);
        }
        snprintf(g_cells[i].name, sizeof(g_cells[i].name), "%s", ent[i].name);
        g_cells[i].addr = addr; g_cells[i].w = w; g_cells[i].h = h;
        g_cells[i].ax = ent[i].ax; g_cells[i].ay = ent[i].ay;
        g_cells[i].nominal = ent[i].nominal;
    }
    g_ncells = (int)N;
    d2_cells_finish();
}

const D2Cell* d2_cell(const char* name)
{
    int i;
    for (i = 0; i < g_ncells; i++)
        if (strcmp(g_cells[i].name, name) == 0) return &g_cells[i];
    return NULL;
}

/* ---------------- 帧边界 / 命令发射 ---------------- */
void d2_begin_frame(uint32_t fb_base)
{
    g_fb = fb_base;
    g_cmds = 0;
    blit2.desc_count = 0;
    /* 计数器跨 32 帧累计，在打印处清零 */
    d2_stats_reset();
}

/* 轴对齐背景线：预烘 1xh / wx1 的实色带 alpha 的 cell，用 op5(ADD) 的 rect 路径一次画完。
 * 斜线做不到（包围盒代价），但 d1=0 的层是轴对齐的 —— 这层从"包围盒 570x119"降到
 * 真实像素数（1x480 或 640x1），是不要改 RTL 就能拿到的唯一一块。 */
static int bake_axis_cell(const char* name, int w, int h, int r, int g, int b, int a)
{
    uint32_t addr = blit2_alloc((uint32_t)w * h * 4);
    uint8_t* d = blit2_ddr() + (addr - DDR_BASE);
    int i, n = w * h;
    for (i = 0; i < n; i++) {
        d[i * 4 + 0] = (uint8_t)b; d[i * 4 + 1] = (uint8_t)g;
        d[i * 4 + 2] = (uint8_t)r; d[i * 4 + 3] = (uint8_t)a;
    }
    if (g_ncells < D2_MAX_CELLS) {
        D2Cell* c = &g_cells[g_ncells];
        snprintf(c->name, sizeof(c->name), "%s", name);
        c->addr = addr; c->w = w; c->h = h; c->ax = 0; c->ay = 0;
        c->nominal = 1.0f;
        return g_ncells++;
    }
    return -1;
}

void d2_bg_cells_bake(int r, int g, int b, int a)
{
    bake_axis_cell("bg_v", 1, FB_H, r, g, b, a);
    bake_axis_cell("bg_h", FB_W, 1, r, g, b, a);
}

/* 轴对齐线段 -> 1 条 rect；否则返回 0（交给 affine 斜线路径） */
int d2_bg_line_axis(float x1, float y1, float x2, float y2, int r, int g, int b, int a)
{
    char nm[8];
    const D2Cell* c;
    int x0, y0, w, h, dx, dy;
    uint32_t dd[20];
    dx = (int)(x2 - x1); dy = (int)(y2 - y1);
    if (dx != 0 && dy != 0) return 0;                  /* 斜线 */
    if (dx == 0 && dy == 0) return 1;
    snprintf(nm, sizeof(nm), "%s", dx == 0 ? "bg_v" : "bg_h");
    c = d2_cell(nm);
    if (!c) return 0;
    if (dx == 0) {                                     /* 竖线：1 x |dy| */
        x0 = (int)(x1 + 0.5f); y0 = (int)(y1 < y2 ? y1 : y2);
        w = 1; h = (dy < 0 ? -dy : dy);
    } else {                                           /* 横线：|dx| x 1 */
        x0 = (int)(x1 < x2 ? x1 : x2); y0 = (int)(y1 + 0.5f);
        w = (dx < 0 ? -dx : dx); h = 1;
    }
    if (x0 < 0) { w += x0; x0 = 0; }
    if (y0 < 0) { h += y0; y0 = 0; }
    if (x0 + w > FB_W) w = FB_W - x0;
    if (y0 + h > FB_H) h = FB_H - y0;
    if (w <= 0 || h <= 0) return 1;
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_ADD;                    /* op5 加算，src 带烘焙好的 alpha */
    dd[1] = c->addr; dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
    dd[5] = (uint32_t)c->w * 4u; dd[6] = FB_STRIDE;
    dd[9] = 255;
    push_cmd(dd);
    d2_stats.cmds++; d2_stats.cmds_rect++; d2_stats.px_bbox += (long)w * h;
    return 1;
}

static uint32_t g_clear_color = 0xFF000000u;   /* 清屏色，也就是平铺 tile 的底色（= key） */
uint32_t d2_clear_color(void) { return g_clear_color; }

void d2_set_clear_color(int r, int g, int b)
{
    g_clear_color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void d2_clear(int r, int g, int b)
{
    uint32_t dd[20];
    uint32_t color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    g_clear_color = color;
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_SOLID;
    dd[2] = g_fb;
    dd[3] = FB_W; dd[4] = FB_H;
    dd[5] = 0; dd[6] = FB_STRIDE;
    dd[7] = color; dd[9] = 255;
    push_cmd(dd);
    d2_stats.cmds++; d2_stats.cmds_rect++;
}

int d2_cmd_count(void) { return g_cmds; }
long d2_bbox_pixels(void) { return d2_stats.px_bbox; }
uint32_t d2_fb_base(void) { return g_fb; }

void d2_stats_reset(void)
{
    memset(&d2_stats, 0, sizeof(d2_stats));
}

/* 描述符预检（照 RTL 的 *_ok 规则）。板端 bml/foe 用的地址/尺寸一旦越界，引擎会用
 * error 1 拒掉整条命令；把它在发射侧打出来，就不用靠猜是"哪条命令、哪个字段"。 */
#ifdef RR_DESC_CHECK
static int desc_problem(const uint32_t d[20], uint32_t* end_out)
{
    uint32_t op = d[0], src = d[1], dst = d[2], w = d[3], h = d[4];
    uint32_t ss = d[5], ds = d[6], sw = d[16], sh = d[17], afop = d[18] & 7u;
    uint32_t flags = d[19];
    uint64_t dest_end = (uint64_t)dst + (uint64_t)(h ? h - 1 : 0) * ds + (uint64_t)w * 4;
    uint64_t src_end;
    *end_out = 0;
    if (op < 1 || op > 8) return 1;
    if (!(w > 0 && w <= 2048 && h > 0 && h <= 2048)) return 2;                   /* dimensions_ok */
    if (!(dst >= 0x100000u && dest_end <= 0x1000000ull && (dst & 3) == 0
          && (ds & 3) == 0 && ds >= w * 4 && ds <= 65532)) return 3;             /* dest_ok */
    if (op == 8) {
        src_end = (uint64_t)src + 96;
        *end_out = (uint32_t)src_end;
        if (!(src >= 0x100000u && src_end <= 0x1000000ull && (src & 3) == 0
              && d[8] <= w && sw <= w - d[8]
              && (src_end <= dst || (uint64_t)src >= dest_end))) return 7;
    } else if (op == 7) {
        int swp = sw && ((sw & (sw - 1)) == 0), shp = sh && ((sh & (sh - 1)) == 0);
        if (!(sw > 0 && sw <= 64 && sh > 0 && sh <= 64 && sw * sh <= 4096
              && afop >= 3 && afop <= 6 && src >= 0x100000u && (src & 3) == 0
              && (ss & 3) == 0 && ss >= sw * 4 && ss <= 65532
              && (!(flags & 1u) || (swp && shp)))) return 4;                     /* dims_aff_ok */
        src_end = (uint64_t)src + (uint64_t)(sh - 1) * ss + (uint64_t)sw * 4;
        *end_out = (uint32_t)src_end;
        if (src_end > 0x1000000ull) return 5;
    } else if (op >= 2) {
        src_end = (uint64_t)src + (uint64_t)(h - 1) * ss + (uint64_t)w * 4;
        *end_out = (uint32_t)src_end;
        if (!(src >= 0x100000u && src_end <= 0x1000000ull && (src & 3) == 0
              && (ss & 3) == 0 && ss >= w * 4 && ss <= 65532)) return 6;         /* source_ok */
    }
    return 0;
}
#endif

static void push_cmd(const uint32_t d[20])
{
#ifdef RR_BULLET_PROF
    uint32_t _tp = d2_tick();
#endif
    if (blit2.desc_count >= 4096) die("descriptor ring overflow (4096 cmds/frame)");
    if (rr_diag_nopush) { g_nopush_cmds++; return; }
#ifdef RR_NO_PUSH
    {   /* 诊断专用：只算几何不写描述符，用来分离“几何计算”与“描述符写 DDR”的代价 */
        extern uint32_t g_nopush_cmds; g_nopush_cmds++; return; }
#endif
#ifdef RR_DESC_CHECK
    {   /* 描述符合法性自检：诊断用。生产路径不跑 —— 每条命令一次 64 位乘除 + 6 个范围判断，
         * 几百条/帧纯属白花（这些命令是本程序生成的，不是外部输入）。
         * 需要时用 -DRR_DESC_CHECK 编译。 */
        uint32_t end = 0;
        int why = desc_problem(d, &end);
        if (why)
            fprintf(stderr,
                    "[draw2] INVALID #%d why=%d op=%u src=%08x dst=%08x w=%u h=%u ss=%u ds=%u "
                    "sw=%u sh=%u afop=%u flags=%u end=%08x\n",
                    (int)blit2.desc_count, why, d[0], d[1], d[2], d[3], d[4], d[5], d[6],
                    d[16], d[17], d[18] & 7u, d[19], end);
    }
#endif
    if (rr_diag_prof) {
        uint32_t t0 = blit2_hal_tick();
        blit2_desc_write((int)blit2.desc_count, d);
        g_t_submit += blit2_hal_tick() - t0;
    } else {
        blit2_desc_write((int)blit2.desc_count, d);
    }
    blit2.desc_count++;
    g_cmds++;
#ifdef RR_BULLET_PROF
    g_t_push += d2_tick() - _tp;
#endif
}

int d2_end_frame(void)
{
    int n = blit2_queue_run();
    return n;
}

/* -fno-builtin 下 fabsf/floorf/ceilf/lrintf 全是库调用；RV32 无 FPU，而 newlib 的
 * lrintf 还会经 double/rint。emit_cell 每帧几百次、每次 6 个 lrintf —— 实测这是
 * 命令生成段（比引擎还慢 3 倍）的头号开销。这里用位运算/直接转换替代：
 * fabs 位清零；floor/ceil 用截断加一次比较（精确）；lrintf 用截断（差 ≤1 个
 * 1/65536 单位，不会改变采样到的纹素）。 */
static inline float d2_fabsf(float x)
{ uint32_t u; memcpy(&u, &x, 4); u &= 0x7fffffffu; memcpy(&x, &u, 4); return x; }
static inline int d2_floorf_i(float x) { int i = (int)x; if (x < (float)i) i--; return i; }
static inline int d2_ceilf_i(float x)  { int i = (int)x; if (x > (float)i) i++; return i; }
#define D2_F2FIX(v) ((uint32_t)(int32_t)((v) * 65536.0f))

/* boss 弹幕的混合算子：max(lighten) 防叠加溢出；-DRR_BULLET_ADD 回到加算。 */
#ifdef RR_BULLET_ADD
#define D2_BULLET_AFOP AF_ADD
#else
#define D2_BULLET_AFOP AF_MAX
#endif

/* 仿射贴图：把 cell（像素偏移相对 anchor）映射到屏幕。
 * M = [[a,b],[c,d]] 是"cell 像素 -> 屏幕像素"的正变换；引擎要的是反查。 */
#ifdef RR_FRAG_PROF
uint32_t g_n_seg, g_t_line, g_t_ec;
#endif
static void emit_cell(const D2Cell* cell, float cx, float cy, float a, float b, float c, float d,
                      int alpha, int afop, int solid_color)
{
#ifdef RR_FRAG_PROF
    uint32_t _te0 = d2_tick();
#endif
    float det = a * d - b * c;
    float x0f, x1f, y0f, y1f, ia, ib, ic, id, u0, v0;
    int x0, y0, bw, bh;
    float corners[4][2];
    int i;
    uint32_t dd[20];
    g_n_ec++;
    if (!cell || d2_fabsf(det) < 1e-9f) { g_b_det++; return; }
    /* cell 四角（相对 anchor）经正变换 */
    corners[0][0] = -cell->ax;              corners[0][1] = -cell->ay;
    corners[1][0] = cell->w - cell->ax;     corners[1][1] = -cell->ay;
    corners[2][0] = cell->w - cell->ax;     corners[2][1] = cell->h - cell->ay;
    corners[3][0] = -cell->ax;              corners[3][1] = cell->h - cell->ay;
    x0f = x1f = cx + a * corners[0][0] + b * corners[0][1];
    y0f = y1f = cy + c * corners[0][0] + d * corners[0][1];
    for (i = 1; i < 4; i++) {
        float px = cx + a * corners[i][0] + b * corners[i][1];
        float py = cy + c * corners[i][0] + d * corners[i][1];
        if (px < x0f) x0f = px; if (px > x1f) x1f = px;
        if (py < y0f) y0f = py; if (py > y1f) y1f = py;
    }
    x0 = d2_floorf_i(x0f) - 1; y0 = d2_floorf_i(y0f) - 1;
    bw = d2_ceilf_i(x1f) + 2 - x0; bh = d2_ceilf_i(y1f) + 2 - y0;
    if (x0 < 0) { bw += x0; u0 = (float)x0; x0 = 0; } else u0 = (float)x0;
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    if (bw <= 0 || bh <= 0) { g_b_clip++; return; }
    /* 裁剪到 BG3 每帧会重画的范围（见 g_cli0/g_cli1）*/
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
        if (bw <= 0) return;
    }
    /* 板端防御：坐标一旦不是有限值（除零/NaN 变换），包围盒会变成天文数字，
     * 引擎会（正确地）以 error 1 拒掉 —— 与其让整批命令里混进废命令，不如就地丢掉
     * 这条退化几何（它本来也是零面积/不可见的）。 */
    if (!(x0f == x0f) || !(y0f == y0f) || !(x1f == x1f) || !(y1f == y1f)) { g_b_nan++; return; }
    if (bw > 4096 || bh > 4096 || bw < -4096 || bh < -4096) { g_b_big++; return; }

    /* 反查：cell 像素 = M^{-1} (p - c) + anchor；引擎再补 +0.5 采样偏移 */
    ia =  d / det; ib = -b / det; ic = -c / det; id = a / det;
    {
        float dx = u0 - cx, dy = (float)y0 - cy;
        u0 = ia * dx + ib * dy + cell->ax + 0.5f;
        v0 = ic * dx + id * dy + cell->ay + 0.5f;
    }

    dd[0] = (solid_color >= 0) ? BL2_SOLID : BL2_AFFINE;
    dd[1] = cell->addr;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)bw; dd[4] = (uint32_t)bh;
    dd[5] = (uint32_t)cell->w * 4u; dd[6] = FB_STRIDE;
    dd[7] = (solid_color >= 0) ? (uint32_t)solid_color : 0u;
    dd[8] = 0; dd[9] = (uint32_t)alpha;
    dd[10] = D2_F2FIX(ia);
    dd[11] = D2_F2FIX(ib);
    dd[12] = D2_F2FIX(ic);
    dd[13] = D2_F2FIX(id);
    dd[14] = D2_F2FIX(u0);
    dd[15] = D2_F2FIX(v0);
    dd[16] = (uint32_t)cell->w; dd[17] = (uint32_t)cell->h;
    dd[18] = (uint32_t)afop; dd[19] = 8; /* immutable atlas, cache within this batch */
    /* 大包围盒的调试打印默认关掉：板端 stderr 直连 UART（115200 波特、阻塞写），
     * 一帧几十行就能吃掉整帧预算（实测 boss 段 79 ms 全是这行打印）。
     * 需要时用 -DD2_BBOX_TRACE 打开。 */
#ifdef D2_BBOX_TRACE
    if ((long)bw * bh > 30000)
        fprintf(stderr, "[draw2] big bbox %dx%d cell=%s\n", bw, bh, cell->name);
#endif
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)bw * bh;
#ifdef RR_FRAG_PROF
    g_t_ec += d2_tick() - _te0;
#endif
}

/* 轴对齐贴图（rot=0/scale=1 的常见情形走同一条路） */
static void emit_cell_rs(const char* name, float sx, float sy, float rot_deg, float scale,
                         int alpha, int afop)
{
    const D2Cell* c = d2_cell(name);
    float th, cs, sn, s;
    if (!c) return;
    th = rot_deg * 3.14159265f / 180.0f;
    cs = cosf(th) * scale; sn = sinf(th) * scale;
    s = scale;
    emit_cell(c, sx, sy, cs, -sn, sn, cs, alpha, afop, -1);
    (void)s;
}

/* 按"1024 一圈"的整数角度贴图：旋转×均匀缩放。
 * 全程整数（矩阵 s16.16）：正变换查表 × scale，反变换有解析解
 * （M = R(θ)·s 时 det = s²、M⁻¹ = R(θ)/s），所以只需要 1 次浮点除法算 1/s、
 * 几次 float→int；不再有每命令 ~35 次的软浮点库调用。 */
static void emit_cell_ang(const D2Cell* c, float sx, float sy, int ang, float scale,
                          int alpha, int afop)
{
    int cx, cy, sc_fix, inv_fix;
    int32_t cs, sn, a, b, cc, d, ia, ib, ic, id;
    int ux[4], uy[4], px[4], py[4];
    int i, x0f, y0f, x1f, y1f, x0, y0, bw, bh;
    uint32_t dd[20];
#ifdef RR_BULLET_PROF
    uint32_t _ta = d2_tick();
#endif
    if (!c || scale == 0.0f) return;
    g_n_ec++;
    if (scale > 8.0f || scale < -8.0f) {   /* 极端缩放退回浮点路径 */
        emit_cell(c, sx, sy, g_cos1024[ang & 1023] * scale, -g_sin1024[ang & 1023] * scale,
                  g_sin1024[ang & 1023] * scale, g_cos1024[ang & 1023] * scale, alpha, afop, -1);
        return;
    }
    ang &= 1023;
    cs = g_cosq[ang]; sn = g_sinq[ang];
    sc_fix  = (int)(scale * 65536.0f);
    inv_fix = (int)(65536.0f / scale);
    a  =  mul16(cs, sc_fix); b  = -mul16(sn, sc_fix);
    cc =  mul16(sn, sc_fix); d  =  mul16(cs, sc_fix);
    ia =  mul16(cs, inv_fix); ib =  mul16(sn, inv_fix);   /* M⁻¹ = [[c, s],[−s, c]]/s */
    ic = -ib;                 id = ia;
    cx = (int)(sx + (sx < 0 ? -0.5f : 0.5f));
    cy = (int)(sy + (sy < 0 ? -0.5f : 0.5f));
    ux[0] = -c->ax;           uy[0] = -c->ay;
    ux[1] = c->w - c->ax;     uy[1] = -c->ay;
    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;
    ux[3] = -c->ax;           uy[3] = c->h - c->ay;
    for (i = 0; i < 4; i++) {
        px[i] = cx + ((a * ux[i] + b * uy[i]) >> 16);
        py[i] = cy + ((cc * ux[i] + d * uy[i]) >> 16);
    }
    x0f = x1f = px[0]; y0f = y1f = py[0];
    for (i = 1; i < 4; i++) {
        if (px[i] < x0f) x0f = px[i];  if (px[i] > x1f) x1f = px[i];
        if (py[i] < y0f) y0f = py[i];  if (py[i] > y1f) y1f = py[i];
    }
    x0 = x0f - 1; y0 = y0f - 1; bw = x1f + 2 - x0; bh = y1f + 2 - y0;
    if (x0 < 0) { bw += x0; x0 = 0; }
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    /* 裁剪到 BG3 每帧会重画的范围（见 g_cli0/g_cli1）*/
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
        if (bw <= 0) return;
    }
    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
#ifdef RR_BULLET_PROF
    g_t_angmath += d2_tick() - _ta;
#endif
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_AFFINE;
    dd[1] = c->addr;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)bw; dd[4] = (uint32_t)bh;
    dd[5] = (uint32_t)c->w * 4u; dd[6] = FB_STRIDE;
    dd[9] = (uint32_t)alpha;
    dd[10] = (uint32_t)ia; dd[11] = (uint32_t)ib;
    dd[12] = (uint32_t)ic; dd[13] = (uint32_t)id;
    dd[14] = (uint32_t)(int32_t)(ia * (x0 - cx) + ib * (y0 - cy) + (c->ax * 65536) + 32768);
    dd[15] = (uint32_t)(int32_t)(ic * (x0 - cx) + id * (y0 - cy) + (c->ay * 65536) + 32768);
    dd[16] = (uint32_t)c->w; dd[17] = (uint32_t)c->h;
    dd[18] = (uint32_t)afop;
    dd[19] = 8; /* immutable atlas source, no writes to it inside this batch */
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)bw * bh;
}

/* ---------------- 世界 -> 屏幕 ---------------- */
/* 世界->屏幕。z==0 时透视系数 15/(15-0) 恒等于 1.0（精确），可以直接跳过
 * 那次软浮点除法 —— 绝大多数精灵（弹/碎片/翼板/自机）都在 z=0，这一条把
 * 每次投影的浮点库调用砍掉三分之一。 */
static inline float w2sx(float x, float z) { return 320.0f + x * D2_PX * (z == 0.0f ? 1.0f : 15.0f / (15.0f - z)); }
static inline float w2sy(float y, float z) { return 240.0f - y * D2_PX * (z == 0.0f ? 1.0f : 15.0f / (15.0f - z)); }

/* ---------------- screen.c 的原语 ---------------- */
#define LINE_SPLIT_PX  48.0f    /* 每段最多这么长（屏幕像素） */
#define LINE_SPLIT_MAX 16       /* 段数上限，别把命令数撑爆 */
/* ---- 整数线段发射：替代浮点 emit_cell 路径 ----
 * 线段矩阵 M = R(theta)*diag(1,-k)（k = L/D2_PX）的逆有解析解：
 *   det = -k, ia = -uy, ib = ux, ic = ux/k, id = uy/k
 * 因此整条线只要 1 次整数开方 + 3 次整数除法，逐段不再做求逆与浮点 bbox。
 * 端点/中点用 s16.16 像素坐标，保留亚像素精度；u0/v0 与 emit_cell_ang 同式。*/
static void emit_seg_i(const D2Cell* c, int32_t cxf, int32_t cyf,
                       int32_t uxf, int32_t uyf, int32_t kf, int32_t invkf, int alpha)
{
    int32_t a, b, cc, d, ia, ib, ic, id;
    int ux[4], uy[4], px[4], py[4];
    int i, x0f, y0f, x1f2, y1f2, x0, y0, bw, bh;
    uint32_t dd[20];
    int cx = (int)((cxf + 32768) >> 16), cy = (int)((cyf + 32768) >> 16);
    a  = -uyf;
    b  = mul16(uxf, kf);
    cc =  uxf;
    d  = mul16(uyf, kf);
    ia = -uyf; ib = uxf;
    ic = mul16(uxf, invkf); id = mul16(uyf, invkf);
    ux[0] = -c->ax;           uy[0] = -c->ay;
    ux[1] = c->w - c->ax;     uy[1] = -c->ay;
    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;
    ux[3] = -c->ax;           uy[3] = c->h - c->ay;
    for (i = 0; i < 4; i++) {
        px[i] = cx + (int)(((int64_t)a * ux[i] + (int64_t)b * uy[i]) >> 16);
        py[i] = cy + (int)(((int64_t)cc * ux[i] + (int64_t)d * uy[i]) >> 16);
    }
    x0f = x1f2 = px[0]; y0f = y1f2 = py[0];
    for (i = 1; i < 4; i++) {
        if (px[i] < x0f) x0f = px[i];  if (px[i] > x1f2) x1f2 = px[i];
        if (py[i] < y0f) y0f = py[i];  if (py[i] > y1f2) y1f2 = py[i];
    }
    x0 = x0f - 1; y0 = y0f - 1; bw = x1f2 + 2 - x0; bh = y1f2 + 2 - y0;
    if (x0 < 0) { bw += x0; x0 = 0; }
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    /* 裁剪到 BG3 每帧会重画的范围（见 g_cli0/g_cli1）*/
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
        if (bw <= 0) return;
    }
    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
    g_n_ec++;
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_AFFINE;
    dd[1] = c->addr;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)bw; dd[4] = (uint32_t)bh;
    dd[5] = (uint32_t)c->w * 4u; dd[6] = FB_STRIDE;
    dd[9] = (uint32_t)alpha;
    dd[10] = (uint32_t)ia; dd[11] = (uint32_t)ib;
    dd[12] = (uint32_t)ic; dd[13] = (uint32_t)id;
    dd[14] = (uint32_t)(int32_t)((int64_t)ia * (x0 - cx) + (int64_t)ib * (y0 - cy) + ((int32_t)c->ax * 65536) + 32768);
    dd[15] = (uint32_t)(int32_t)((int64_t)ic * (x0 - cx) + (int64_t)id * (y0 - cy) + ((int32_t)c->ay * 65536) + 32768);
    dd[16] = (uint32_t)c->w; dd[17] = (uint32_t)c->h;
    dd[18] = (uint32_t)AF_ADD;
    dd[19] = 8;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)bw * bh;
}

static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)
{
    float dx, dy;
    int nseg, i;
    int32_t x1f, y1f, x2f, y2f, dxf, dyf, Lf, uxf, uyf, kf, invkf;
    int Lpx;
    g_n_line++;
    if (!c) return;
    {   /* 出屏剔除放在 sqrt/分段/bbox 之前：整条线（含贴图高度方向的最大延伸）都在屏外
         * 就直接丢。板上实测爆炸帧 1024 次 emit_cell 有 896 次是算完 bbox 才判出界。 */
        float pad = (float)c->h + 4.0f;
        float lo_x = (x1 < x2 ? x1 : x2) - pad, hi_x = (x1 < x2 ? x2 : x1) + pad;
        float lo_y = (y1 < y2 ? y1 : y2) - pad, hi_y = (y1 < y2 ? y2 : y1) + pad;
        if (hi_x < 0.0f || lo_x > (float)FB_W || hi_y < 0.0f || lo_y > (float)FB_H) return;
    }
    dx = x2 - x1; dy = y2 - y1;
    x1f = (int32_t)(x1 * 65536.0f); y1f = (int32_t)(y1 * 65536.0f);
    x2f = (int32_t)(x2 * 65536.0f); y2f = (int32_t)(y2 * 65536.0f);
    dxf = x2f - x1f; dyf = y2f - y1f;
    {
        int64_t ls = (int64_t)dxf * dxf + (int64_t)dyf * dyf;
        Lf = (int32_t)rr_isqrt64((uint64_t)ls);          /* s16.16 长度 */
    }
    if (Lf < 32768) return;                              /* < 0.5 px：与原 L<0.5 同义 */
    Lpx = (int)(Lf >> 16);
    {   /* ux,uy = d/L；k = L/D2_PX；invk = D2_PX/L —— 整条线只做 3 次整数除法 */
        int32_t dpf = (int32_t)(D2_PX * 65536.0f);
        uxf = (int32_t)(((int64_t)dxf * 65536) / Lf);
        uyf = (int32_t)(((int64_t)dyf * 65536) / Lf);
        kf = (int32_t)(((int64_t)Lf << 16) / dpf);
        invkf = (int32_t)(((int64_t)dpf << 16) / Lf);
    }
    /* 斜线按包围盒付费（45° 长线 ≈ L²/2）。沿长度切成 k 段、每段取贴图 v 子矩形，
     * 面积约降 1/k；贴图沿长度均匀（只有最起点 1 texel 透明端），所以视觉无缝。 */
    if (rr_diag_nosplit || getenv("RR_LINE_NOSPLIT")) nseg = 1;
    else nseg = (int)((float)Lpx / LINE_SPLIT_PX) + 1;
    if (nseg > LINE_SPLIT_MAX) nseg = LINE_SPLIT_MAX;
#ifdef RR_FRAG_PROF
    g_n_seg += (uint32_t)nseg;
#endif
    if (nseg <= 1) {
        emit_seg_i(c, (int32_t)((x1 + x2) * 32768.0f), (int32_t)((y1 + y2) * 32768.0f),
                   uxf, uyf, kf, invkf, alpha);
        return;
    }
    for (i = 0; i < nseg; i++) {
        float t0 = (float)i / (float)nseg, t1 = (float)(i + 1) / (float)nseg;
        int v0 = (int)(t0 * (float)c->h + 0.5f);
        int v1 = (int)(t1 * (float)c->h + 0.5f);
        float sx1 = x1 + dx * t0, sy1 = y1 + dy * t0;
        float sx2 = x1 + dx * t1, sy2 = y1 + dy * t1;
        D2Cell sub = *c;
        if (v1 - v0 < 1) v1 = v0 + 1;
        if (v1 > c->h) v1 = c->h;
        if (v0 >= v1) continue;
        {   /* 分段后逐段剔除：该段整体在屏外（含贴图高度方向的延伸）就跳过，不建命令 */
            float pad = (float)c->h + 4.0f;
            if ((sx1 < -pad && sx2 < -pad) || (sx1 > (float)FB_W + pad && sx2 > (float)FB_W + pad) ||
                (sy1 < -pad && sy2 < -pad) || (sy1 > (float)FB_H + pad && sy2 > (float)FB_H + pad))
                continue;
        }
        sub.addr = c->addr + (uint32_t)v0 * (uint32_t)c->w * 4u;
        sub.ay = c->ay - v0;
        sub.h = v1 - v0;
        emit_seg_i(&sub, (int32_t)((sx1 + sx2) * 32768.0f), (int32_t)((sy1 + sy2) * 32768.0f),
                   uxf, uyf, kf, invkf, alpha);
    }
}

static void emit_line(float x1, float y1, float x2, float y2, const char* cellname, int alpha)
{
    emit_line_c(d2_cell(cellname), x1, y1, x2, y2, alpha);
}

void d2_line(float x1, float y1, float z1, float x2, float y2, float z2,
             int r, int g, int b, int a)
{
    (void)r; (void)g; (void)b; (void)a;
    emit_line_c(g_line_c, w2sx(x1, z1), w2sy(y1, z1), w2sx(x2, z2), w2sy(y2, z2), a);
}

void d2_line_part(float x1, float y1, float z1, float x2, float y2, float z2,
                  int r, int g, int b, int a, int len)
{
    float f = (float)len / 256.0f;
    (void)r; (void)g; (void)b; (void)a;
    emit_line_c(g_line_c, w2sx(x1, z1), w2sy(y1, z1),
                w2sx(x1 + (x2 - x1) * f, z1 + (z2 - z1) * f),
                w2sy(y1 + (y2 - y1) * f, z1 + (z2 - z1) * f), a);
}

/* ---- 整数三角形发射（通用 2x2 仿射）----
 * 用于 d2_square（boss 翼板）：逆矩阵只需 1 次除法（1/det）+ 4 次 mul16。*/
static void emit_tri_i(const D2Cell* c, int32_t x0f, int32_t y0f,
                       int32_t axf, int32_t ayf, int32_t bxf, int32_t byf, int alpha)
{
    int32_t detf, inv_det, ia, ib, ic, id;
    int ux[4], uy[4], px[4], py[4];
    int i, bx0, by0, bx1, by1, x0, y0, bw, bh;
    uint32_t dd[20];
    int x0i = (int)((x0f + 32768) >> 16), y0i = (int)((y0f + 32768) >> 16);
    detf = (int32_t)(((int64_t)axf * byf - (int64_t)bxf * ayf) >> 16);
    if (detf == 0) return;
    inv_det = (int32_t)(((int64_t)1 << 32) / detf);
    ia =  mul16(byf, inv_det);
    ib = -mul16(bxf, inv_det);
    ic = -mul16(ayf, inv_det);
    id =  mul16(axf, inv_det);
    ux[0] = -c->ax;           uy[0] = -c->ay;
    ux[1] = c->w - c->ax;     uy[1] = -c->ay;
    ux[2] = c->w - c->ax;     uy[2] = c->h - c->ay;
    ux[3] = -c->ax;           uy[3] = c->h - c->ay;
    for (i = 0; i < 4; i++) {
        px[i] = x0i + (int)(((int64_t)axf * ux[i] + (int64_t)bxf * uy[i]) >> 16);
        py[i] = y0i + (int)(((int64_t)ayf * ux[i] + (int64_t)byf * uy[i]) >> 16);
    }
    bx0 = bx1 = px[0]; by0 = by1 = py[0];
    for (i = 1; i < 4; i++) {
        if (px[i] < bx0) bx0 = px[i];  if (px[i] > bx1) bx1 = px[i];
        if (py[i] < by0) by0 = py[i];  if (py[i] > by1) by1 = py[i];
    }
    x0 = bx0 - 1; y0 = by0 - 1; bw = bx1 + 2 - x0; bh = by1 + 2 - y0;
    if (x0 < 0) { bw += x0; x0 = 0; }
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    /* 裁剪到 BG3 每帧会重画的范围（见 g_cli0/g_cli1）*/
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
        if (bw <= 0) return;
    }
    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
    g_n_ec++;
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_AFFINE;
    dd[1] = c->addr;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)bw; dd[4] = (uint32_t)bh;
    dd[5] = (uint32_t)c->w * 4u; dd[6] = FB_STRIDE;
    dd[9] = (uint32_t)alpha;
    dd[10] = (uint32_t)ia; dd[11] = (uint32_t)ib;
    dd[12] = (uint32_t)ic; dd[13] = (uint32_t)id;
    dd[14] = (uint32_t)(int32_t)((int64_t)ia * (x0 - x0i) + (int64_t)ib * (y0 - y0i) + ((int32_t)c->ax * 65536) + 32768);
    dd[15] = (uint32_t)(int32_t)((int64_t)ic * (x0 - x0i) + (int64_t)id * (y0 - y0i) + ((int32_t)c->ay * 65536) + 32768);
    dd[16] = (uint32_t)c->w; dd[17] = (uint32_t)c->h;
    dd[18] = (uint32_t)AF_ADD;
    dd[19] = 8;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)bw * bh;
}
void d2_square(float x1, float y1, float z1, float x2, float y2, float z2,
               float x3, float y3, float z3, float x4, float y4, float z4,
               int r, int g, int b)
{
    /* 仿射把三角形映射成三角形：四边形拆两个三角，各一次 tri_unit 贴图。
     * 用启动时缓存好的 g_tri_c —— 原来这里每次调 d2_cell()，那是 85 个 cell 的线性
     * strcmp；d2_square 每帧 56 次调用 × 2 个三角 = 112 次查找，是 boss 段的主要开销。 */
    const D2Cell* tri = g_tri_c;
    float vx[4], vy[4];
    int i;
    (void)r; (void)g; (void)b;
    g_n_sq++;
    if (!tri) return;
    vx[0] = w2sx(x1, z1); vy[0] = w2sy(y1, z1);
    vx[1] = w2sx(x2, z2); vy[1] = w2sy(y2, z2);
    vx[2] = w2sx(x3, z3); vy[2] = w2sy(y3, z3);
    vx[3] = w2sx(x4, z4); vy[3] = w2sy(y4, z4);
    {   /* 整数路径：1/D2_PX 用预先算好的定点倒数，逆矩阵 1 次除法（见 emit_tri_i）*/
        int32_t x0f = (int32_t)(vx[0] * 65536.0f), y0f = (int32_t)(vy[0] * 65536.0f);
        for (i = 0; i < 2; i++) {
            int32_t axf = mul16((int32_t)((vx[i + 1] - vx[0]) * 65536.0f), g_inv_dpx);
            int32_t ayf = mul16((int32_t)((vy[i + 1] - vy[0]) * 65536.0f), g_inv_dpx);
            int32_t bxf = mul16((int32_t)((vx[i + 2] - vx[0]) * 65536.0f), g_inv_dpx);
            int32_t byf = mul16((int32_t)((vy[i + 2] - vy[0]) * 65536.0f), g_inv_dpx);
            /* 原版 screen.c drawSquare: glColor4ub(r,g,b,64) —— 填充只有 25% alpha。
             * 这里原来给 255，实物上亮了 4 倍。 */
            emit_tri_i(tri, x0f, y0f, axf, ayf, bxf, byf, 64);
        }
    }
}

void d2_star(int f, float x, float y, float z, int r, int g, int b, float size)
{
    /* screen.c: drawStar —— 贴 star/smoke 的四边形，size 是半边长（世界单位） */
    const D2Cell* c = g_star_c[f ? 1 : 0];
    float sx = w2sx(x, z), sy = w2sy(y, z);
    float scale;
    int alpha;
    if (!c) return;
    scale = (2.0f * size) / c->nominal;        /* cell nominal 是四边形跨度 */
    alpha = (r > 255 ? 255 : (r < 0 ? 0 : r)); /* 原版用 (r,g,b)=(df,df,df) */
    (void)g; (void)b;
    emit_cell_ang(c, sx, sy, 0, scale, alpha, AF_ADD);
}

void d2_core(float x, float y, int cnt, int r, int g, int b)
{
    /* screen.c: drawCore —— 中心方块 + 四环；环按 cnt 自转/摆动，颜色随受击态 */
    float sx = w2sx(x, 0.0f), sy = w2sy(y, 0.0f);
    int i;
    int dmg = !(r == 240 && g == 240 && b == 120);
    emit_cell_ang(g_core_c[dmg ? 1 : 0], sx, sy, 0, 1.0f, 255, AF_ADD);
    for (i = 0; i < 4; i++) {
        float cy = sy + (0.5f - 0.2f * i) * D2_PX;      /* 原版 cy = y - CORE_HEIGHT*2.5 + i*CORE_HEIGHT */
        int d1 = (cnt * (4 + i)) & 1023;
        int d2v = (sctbl_shared((cnt * (5 + i)) & 1023) / 4) & 1023;
        int frame = (d2v / 256) % 4;
        emit_cell_ang(g_ring_c[frame][dmg ? 1 : 0], sx, cy, d1, 1.0f, 255, AF_ADD);
    }
}

void d2_shape(float x, float y, float size, int d, int cnt, int type, int colorIdx)
{
#ifdef RR_BULLET_PROF
    uint32_t _ts = d2_tick();
#endif
    /* 与 Python 合成器一致：cell 名 = bullet_t{shape}_c{color%4}，scale = size/0.36。
     * colorIdx 直接来自游戏层（foe.cc 的 bulletColor 下标），不再从 RGB 反推。 */
    const D2Cell* c;
    float sx = w2sx(x, 0.0f), sy = w2sy(y, 0.0f);
    int ci = (colorIdx & 3);
    int ang;
    /* 角度本来就只有 1024 档（游戏的角度单位），直接算整数下标查表 */
    switch (type) {
    case 0: case 2: case 5: ang = d & 1023; break;
    case 1: ang = (cnt * 23) & 1023; break;
    case 3: ang = (cnt * 37) & 1023; break;
    case 4: ang = (cnt * 53) & 1023; break;
    default: ang = (cnt * 13) & 1023; break;
    }
    if (type < 0 || type > 7) return;   /* 越界弹型原来查不到 cell，这里同样跳过 */
    c = g_bullet_c[type][ci];
    if (!c) return;
#ifdef RR_BULLET_PROF
    g_t_shape += d2_tick() - _ts;
#endif
    /* 弹幕叠加：默认 max（lighten）—— 多颗叠一起取最大值，不会累加溢出到白。
     * 想回到原版的加算观感，编译时加 -DRR_BULLET_ADD。 */
    emit_cell_ang(c, sx, sy, ang, size / c->nominal, 255, D2_BULLET_AFOP);
}

void d2_shape_dmg(float x, float y, float size, int d, int cnt, int type, int colorIdx)
{
    d2_shape(x, y, size, d, cnt, type, colorIdx);   /* 受击闪色由游戏层决定 cell，暂同色 */
}

void d2_laser(float x, float y, float width, float height,
              int c0, int c1, int c2, int c3, int cnt, int t)
{
    int h = (c0 / 32) % 8;
    float sx = w2sx(x, 0.0f), sy = w2sy(y, 0.0f);
    (void)width; (void)height; (void)c1; (void)c2; (void)c3; (void)cnt;
    emit_cell_ang(g_laser_c[t % 3][h], sx, sy, 0, 1.0f, 255, AF_ADD);
}

void d2_ship_shape(float x, float y, float d, int inv)
{
    float sx = w2sx(x, 0.0f), sy = w2sy(y, 0.0f);
    if (inv) { emit_cell_ang(g_ship_inv_c, sx, sy, 0, 1.0f, 255, AF_ADD); return; }
    {
        int phase = ((int)(d / 11.25f)) % 4;
        if (phase < 0) phase += 4;
        emit_cell_ang(g_ship_c[phase], sx, sy, 0, 1.0f, 255, AF_ADD);
    }
}

/* screen.c: drawShot —— IKA/GW 的自机弹。原版是 ±width × ±height 的四边形
 * （两条边 + 渐变填充），这里换成图集的 shot_c* 精灵：按弹的高度定尺寸（2*height
 * 是原版四边形的全高），旋转 d。 */
void d2_shot(float x, float y, float d, int color, float width, float height)
{
    const D2Cell* c = g_shot_c[color % 3];
    float px = w2sx(x, 0.0f), py = w2sy(y, 0.0f);
    float sc;
    int ang;
    (void)width;
    if (!c) return;
    sc = (2.0f * height) / c->nominal;
    ang = (int)(d * (1024.0f / 360.0f));    /* 弹的 d 是角度 float，量化到 1024 档 */
    emit_cell_ang(c, px, py, ang, sc, 240, AF_ADD);
}

uint32_t g_n_fragcall;
uint32_t g_b_det, g_b_clip, g_b_nan, g_b_big;
#ifdef RR_FRAG_PROF
uint32_t g_n_fragdraw;
#endif
void d2_frag(float x, float y, float z, float width, int r, int g, int b, int a,
             int d1, int d2, int cp, int cidx)
{
    g_n_fragcall++;
#ifdef RR_FRAG_PROF
    g_n_fragdraw++;
#endif
    /* frag.c: drawRollLine —— 以 (x,y,z) 为中心、绕 Z 转 d1、长 2*width 的线段 */
    const D2Cell* c = (cp >= 0 && cp < 8) ? g_frag_c[cp][cidx & 1] : NULL;
    float sx = w2sx(x, z), sy = w2sy(y, z);
    int ang = d1 & 1023;
    float wpx = width * D2_PX;
    float ex = g_sin1024[ang] * wpx, ey = -g_cos1024[ang] * wpx;
    (void)r; (void)g; (void)b; (void)a; (void)d2;
    if (!c) c = g_line_c;                  /* 该配色没预烘就退回白线 */
    emit_line_c(c, sx - ex, sy - ey, sx + ex, sy + ey, a);
}

/* rr.c drawTitleBoard：把 title 贴图铺到 (350,78)-(470,114) 那块矩形。 */
void d2_title_logo(int x0, int y0, int x1, int y1)
{
    const D2Cell* c = d2_cell("title");
    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    float sx, sy;
    if (!c || c->w <= 0 || c->h <= 0) return;
    sx = (float)(x1 - x0) / (float)c->w;
    sy = (float)(y1 - y0) / (float)c->h;
    emit_cell(c, cx, cy, sx, 0.0f, 0.0f, sy, 255, AF_ADD, -1);
}

void d2_box(float x, float y, float width, float height, int r, int g, int b)
{
    /* drawBox：SOLID 填充矩形（UI 血条） */
    int x0 = (int)(x - width), y0 = (int)(y - height);
    int w = (int)(2.0f * width), h = (int)(2.0f * height);
    uint32_t dd[20];
    uint32_t color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    if (w <= 0 || h <= 0) return;
    if (x0 < 0) { w += x0; x0 = 0; }
    if (y0 < 0) { h += y0; y0 = 0; }
    if (x0 + w > FB_W) w = FB_W - x0;
    if (y0 + h > FB_H) h = FB_H - y0;
    if (w <= 0 || h <= 0) return;
    if (g_cli0 > 0 || g_cli1 < FB_W) {   /* 与精灵同一裁剪范围 */
        if (x0 < g_cli0) { w -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + w > g_cli1) w = g_cli1 - x0;
        if (w <= 0) return;
    }
    g_n_box++;
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_SOLID;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
    dd[5] = 0; dd[6] = FB_STRIDE;
    dd[7] = color; dd[9] = 255;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_rect++;
}

void d2_bg_line(float x1, float y1, float x2, float y2, const char* cell, int r, int g, int b, int a)
{
    (void)r; (void)g; (void)b;
    emit_line(x1, y1, x2, y2, cell, a);      /* 背景线 alpha 100/50，别丢 */
}

/* ---------------- 背景平面：wrap 平铺（1 层 = 1 条命令） ----------------
 * 原来一层网格要发 xn+yn 条 affine（每条线一个包围盒，斜线 570x119），
 * 实测占整帧周期 ~73%。这里把"一个格距"烘成 64x32 的 tile（左列/顶行各 1 texel 的线），
 * 用引擎的 wrap（cfg_flags[0]，源坐标按 2 的幂取模）铺满整层：
 * 采样周期 = tile 尺寸，所以 tile 必须 2 的幂（64x32 ✓，sw*sh=2048 ≤ 4096 ✓）。
 * 线宽 = 1 texel ≈ 1.09 屏幕像素（64 texel 覆盖一个 3 单位格 ≈ 69.5 px）。 */
static uint32_t g_bg_tile_addr;
/* BG3 的线宽阈值（texel 单位）：像素中心到网格线的距离 < 半个像素才画线。
 * |grad u| = kx/s_（与平面旋转无关），所以两个阈值对所有层都相同。 */
static float g_bg_uhalf, g_bg_vhalf;
static uint32_t g_bg_audit_desc[3][20];
static unsigned g_bg_audit_count;
static int g_bg_collect;
const uint32_t* d2_bg_audit_desc(unsigned plane) { return g_bg_audit_desc[plane % 3]; }
void d2_bg_collect(int enable) { g_bg_collect=enable; if(enable) g_bg_audit_count=0; }
static int g_bg3_field_only;
static int g_bg3_bleed = 32;
void d2_bg3_set_field_only(int on) { g_bg3_field_only = on ? 1 : 0; }
void d2_bg3_submit(void)
{
#ifdef RR_BOARD
    uint32_t addr=blit2_ring_bg_params();
    uint32_t* params=(uint32_t*)(uintptr_t)addr;
    uint32_t dd[20]={0};
    unsigned p,j;
    for(p=0;p<3;p++) {
        const uint32_t* d=g_bg_audit_desc[p];
        for(j=0;j<6;j++) params[p*8+j]=d[j+10];
        params[p*8+6]=*(const uint32_t*)(uintptr_t)d[1];
        params[p*8+7]=1;
    }
    dd[0]=BL2_BG3; dd[1]=addr; dd[2]=g_fb; dd[3]=FB_W; dd[4]=FB_H;
    dd[6]=FB_STRIDE; dd[7]=g_clear_color; dd[8]=160; dd[16]=320;
    dd[5]=(uint32_t)(g_bg3_field_only ? 1u : 0u) | ((uint32_t)g_bg3_bleed << 8);   /* bit0=只写场地, bit[15:8]=边带 */
    dd[10] = (uint32_t)(int32_t)(g_bg_uhalf * 65536.0f + 0.5f);   /* 半个像素 = 多少 texel */
    dd[13] = (uint32_t)(int32_t)(g_bg_vhalf * 65536.0f + 0.5f);
    push_cmd(dd);
    d2_stats.cmds++; d2_stats.px_bbox+=(long)FB_W*FB_H;
#endif
}

/* 烘一张 64x32 的网格 tile：线 = "清屏色 + div255(线色 * 有效 alpha)"（就是逐线 ADD 的
 * 结果，因为 tile 底色 == 清屏色 == key，其它层不写 -> 合成等价），其余 = 清屏色。
 * 配合 flags bit1（KEY 只写）整条命令不读 dst：affine 路径的代价从"每 32 像素块一次
 * dst 读突发"降到纯写突发。cellname 非空时线色取图集该 cell 最亮 texel 的 RGB（图集是
 * 像素预乘的），有效 alpha = div255(cell_alpha * a)（与逐线 affine 同式）；cellname 为
 * NULL 时线色就是 (lr,lg,lb)、有效 alpha = a（与逐线轴对齐 rect 路径同式）。 */
uint32_t d2_bg_tile_make(const char* cellname, int a, int lr, int lg, int lb,
                         int cr, int cg, int cb)
{
    int x, y, i, best = -1, ba = -1, eff;
    const D2Cell* lu = cellname ? d2_cell(cellname) : NULL;
    if (lu) {
        const uint8_t* p = blit2_ddr() + (lu->addr - DDR_BASE);
        for (i = 0; i < lu->w * lu->h; i++)
            if (p[(size_t)i * 4 + 3] > ba) { ba = p[(size_t)i * 4 + 3]; best = i; }
        if (best >= 0 && ba > 0) {
            lb = p[(size_t)best * 4 + 0];      /* BGRA */
            lg = p[(size_t)best * 4 + 1];
            lr = p[(size_t)best * 4 + 2];
            eff = (ba * a) / 255;
        } else { eff = a; }
    } else { eff = a; }
    {
        uint8_t bg[4], ln[4];
        bg[0] = (uint8_t)cb; bg[1] = (uint8_t)cg; bg[2] = (uint8_t)cr; bg[3] = 255;
        /* 逐线 ADD：out = clear + div255(line * eff)，clamp 到 255 */
        {
            int add_b = (lb * eff + 127) / 255, add_g = (lg * eff + 127) / 255, add_r = (lr * eff + 127) / 255;
            int nb = cb + add_b, ng = cg + add_g, nr = cr + add_r;
            ln[0] = (uint8_t)(nb > 255 ? 255 : nb);
            ln[1] = (uint8_t)(ng > 255 ? 255 : ng);
            ln[2] = (uint8_t)(nr > 255 ? 255 : nr);
            ln[3] = 255;
        }
        {
            uint32_t addr = blit2_alloc(64u * 32u * 4u);
            uint8_t* d = blit2_ddr() + (addr - DDR_BASE);
            for (y = 0; y < 32; y++)
                for (x = 0; x < 64; x++) {
                    uint8_t* o = d + ((size_t)y * 64u + (size_t)x) * 4u;
                    const uint8_t* src = (x == 0 || y == 0) ? ln : bg;
                    o[0] = src[0]; o[1] = src[1]; o[2] = src[2]; o[3] = src[3];
                }
            g_bg_tile_addr = addr;
            return addr;
        }
    }
}

void d2_bg_plane_tile(uint32_t tile, float theta_deg, float phx, float phy,
                      float cell_w, float cell_h, int x0, int y0, int w, int h,
                      uint32_t key)
{
    const float m = 15.0f / 25.0f;           /* z = -10 的透视放大 */
    const float s_ = D2_PX * m;              /* 世界单位 -> 屏幕像素 */
    float th = theta_deg * 3.14159265f / 180.0f;
    float cs = cosf(th), sn = sinf(th);
    float kx = 64.0f / cell_w, ky = 32.0f / cell_h;      /* texel / 世界单位 */
    g_bg_uhalf = 0.5f * kx / s_;                        /* 半像素 = 0.5*|grad u| 个 texel */
    g_bg_vhalf = 0.5f * ky / s_;
    float m00 =  kx * cs / s_, m01 = -kx * sn / s_;
    float m10 = -ky * sn / s_, m11 = -ky * cs / s_;
    /* 反查 u0/v0：u = kx*(wx-phx)，wx = cs*X + sn*Y，X=(sx-320)/s_，Y=(240-sy)/s_
     * => u0 = u(sx=0,sy=0) = -m00*320 - m01*240 - kx*phx（m01 的符号别写反）；
     * 目标只画场地子矩形时，再把 u0 平移到 (x0,y0)。 */
    float u0 = -m00 * 320.0f - m01 * 240.0f - kx * phx + 0.5f + m00 * (float)x0 + m01 * (float)y0;
    float v0 = -m10 * 320.0f - m11 * 240.0f - ky * phy + 0.5f + m10 * (float)x0 + m11 * (float)y0;
    uint32_t dd[20];
    dd[0] = BL2_AFFINE;                      /* op7：只有 affine 路径认 wrap */
    dd[1] = tile;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
    dd[5] = 64u * 4u; dd[6] = FB_STRIDE;     /* ss >= sw*4：tile 行紧排 */
    dd[7] = 0; dd[8] = key; dd[9] = 255u;   /* key 由调用者给：底层传"不可出现的颜色"=整屏覆盖 */
    dd[10] = (uint32_t)(int32_t)lrintf(m00 * 65536.0f);
    dd[11] = (uint32_t)(int32_t)lrintf(m01 * 65536.0f);
    dd[12] = (uint32_t)(int32_t)lrintf(m10 * 65536.0f);
    dd[13] = (uint32_t)(int32_t)lrintf(m11 * 65536.0f);
    dd[14] = (uint32_t)(int32_t)lrintf(u0 * 65536.0f);
    dd[15] = (uint32_t)(int32_t)lrintf(v0 * 65536.0f);
    dd[16] = 64u; dd[17] = 32u;
    dd[18] = AF_BLEND;                       /* 被 flags bit1 覆盖成 KEY，占位过校验 */
    dd[19] = 1u | 2u;                        /* bit0 = wrap（平铺），bit1 = 带 key 的只写层 */
    memcpy(g_bg_audit_desc[g_bg_audit_count++ % 3], dd, sizeof(dd));
    if(g_bg_collect) return;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)w * h;
}
