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
#include "rr_fastmath.h"  /* 线段/三角形的等价硬件浮点实现（见该头文件） */
void el_flush(void);   /* defined with the element fast path below */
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

#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
extern void blit_fence(void);
extern void sync_cache(void);
/* Same 640x480 -> 480x360 edge mapping the adapter applies to every command
   (rr_port.c: map_rect). The deferred CPU painter must use identical edges or
   the HUD would shift by a pixel against the engine-drawn parts. */
extern void rr_map_box(int x0,int y0,int w,int h,int* mx,int* my,int* mw,int* mh);
/* Deferred solid-rect queue. The HUD and its letter glyphs are the last thing
   drawn in every frame, so instead of spending one engine command each (~68 per
   frame, a quarter of the whole command count, ~13 us of CPU submission plus
   ~20 us of engine time each) they are collected here and painted by the CPU
   once the engine has drained. Pixel result is identical: the engine's op1
   solid fill writes the same 32-bit colour to the same mapped rectangle. */
#define D2_BOXQ_MAX 512u
static struct { uint16_t x,y,w,h; uint32_t color; } d2_boxq[D2_BOXQ_MAX]
    __attribute__((section(".ddr_bss"),aligned(64)));
static unsigned d2_boxq_n;
void d2_flush_boxes(void)
{
    unsigned i;
    if(!d2_boxq_n)return;
    /* Ordered SOLID fills at end of render. No fence here — blit_batch_end
       drains once. CPU paint after that missed vblank on the title's 300
       boxes (scanout underflow=8). */
    {
        static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
        for(i=0;i<d2_boxq_n;i++){
            memset(dd,0,sizeof(dd));
            dd[0]=BL2_SOLID;
            dd[2]=g_fb+(uint32_t)d2_boxq[i].y*FB_STRIDE+(uint32_t)d2_boxq[i].x*4u;
            dd[3]=d2_boxq[i].w; dd[4]=d2_boxq[i].h;
            dd[5]=0; dd[6]=FB_STRIDE;
            dd[7]=d2_boxq[i].color; dd[9]=255;
            push_cmd(dd);
        }
        d2_boxq_n=0;
    }
}
#endif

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
/* 只存 1/4 圈（256 项），其余象限查表时翻符号 —— 数值逐位不变（取负在 IEEE
 * 里是精确的），4 张表从 16 KiB 降到 4 KiB，正好装进 4 KiB 的 D-cache。
 * 1024 项时弹幕/碎片每帧上千次随机查表会持续颠簸（实测 8 KiB 工作集
 * 104 cycle/op，4 KiB 只有 44）。 */
#define D2_TRIG_N 256
static float g_cos1024[D2_TRIG_N], g_sin1024[D2_TRIG_N];
/* 同一张表的 s16.16 整数版：热路径用它做整数矩阵运算（RV32 上每个软浮点
 * 库调用约 2k 周期，整数只有几条指令）。 */
static int32_t g_cosq[D2_TRIG_N], g_sinq[D2_TRIG_N];
/* 无分支：q&1 选 sin/cos，(q==1||q==2) 决定符号。 */
static inline float d2_cosf(int a){int i=a&255,q=(a>>8)&3;float v=(q&1)?g_sin1024[i]:g_cos1024[i];return (q==1||q==2)?-v:v;}
static inline float d2_sinf(int a){int i=a&255,q=(a>>8)&3;float v=(q&1)?g_cos1024[i]:g_sin1024[i];return (q==2||q==3)?-v:v;}
static inline int32_t d2_cosi(int a){int i=a&255,q=(a>>8)&3;int32_t v=(q&1)?g_sinq[i]:g_cosq[i];return (q==1||q==2)?-v:v;}
static inline int32_t d2_sini(int a){int i=a&255,q=(a>>8)&3;int32_t v=(q&1)?g_cosq[i]:g_sinq[i];return (q==2||q==3)?-v:v;}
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
    for (i = 0; i < D2_TRIG_N; i++) {      /* 只烘 1/4 圈；其余象限查表时翻符号 */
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
    /* Cached DDR scratch: the OCR stack made this the single most expensive
       part of every command (see rr_port.c pushbench). */
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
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
    /* Cached DDR scratch: the OCR stack made this the single most expensive
       part of every command (see rr_port.c pushbench). */
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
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
    int n;
    el_flush();                 /* the front end appends its descriptors first */
    n = blit2_queue_run();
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

/* 65536/D2_PX_FIX 与 D2_PX_FIX*65536 的编译期常数：线长换算 kf/invkf 用。 */
#define D2_PX_INV_FIX (65536.0 / (double)D2_PX_FIX)
#define D2_PX_FIX_65536 ((double)D2_PX_FIX * 65536.0)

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
    /* Cached DDR scratch: the OCR stack made this the single most expensive
       part of every command (see rr_port.c pushbench). */
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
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
    if (b == 0.0f && c == 0.0f) {
        /* 轴对齐缩放（d2_star / emit_cell_rs 的常见情形，boss 每帧几百次）：
           ib/ic 必然是 ±0，直接给 -0.0f，省掉两次浮点除法。后续只做
           D2_F2FIX(±0)=0 与加法，-0.0f 与 -0/det 的结果逐位一致。 */
        ia = d / det; ib = -0.0f; ic = -0.0f; id = a / det;
    } else {
        ia =  d / det; ib = -b / det; ic = -c / det; id = a / det;
    }
    {
        float dx = u0 - cx, dy = (float)y0 - cy;
        u0 = ia * dx + ib * dy + cell->ax + 0.5f;
        v0 = ic * dx + id * dy + cell->ay + 0.5f;
    }

    /* 大包围盒的调试打印默认关掉：板端 stderr 直连 UART（115200 波特、阻塞写），
     * 一帧几十行就能吃掉整帧预算（实测 boss 段 79 ms 全是这行打印）。
     * 需要时用 -DD2_BBOX_TRACE 打开。 */
#ifdef D2_BBOX_TRACE
    if ((long)bw * bh > 30000)
        fprintf(stderr, "[draw2] big bbox %dx%d cell=%s\n", bw, bh, cell->name);
#endif
    if (solid_color >= 0) {
        /* SOLID 仍走描述符路径（d2_box 现在由 CPU 直绘，这里只剩极少数调用） */
        dd[0]=BL2_SOLID; dd[1]=cell->addr;
        dd[2]=g_fb+(uint32_t)y0*FB_STRIDE+(uint32_t)x0*4u;
        dd[3]=(uint32_t)bw; dd[4]=(uint32_t)bh; dd[5]=(uint32_t)cell->w*4u; dd[6]=FB_STRIDE;
        dd[7]=(uint32_t)solid_color; dd[8]=0; dd[9]=(uint32_t)alpha;
        for(int _i=10;_i<20;_i++)dd[_i]=0;
        push_cmd(dd);
        d2_stats.cmds++; d2_stats.cmds_rect++;
    } else if (rr_submit_affine(cell->addr,g_fb+(uint32_t)y0*FB_STRIDE+(uint32_t)x0*4u,
                                (uint32_t)bw,(uint32_t)bh,FB_STRIDE,
                                (int32_t)D2_F2FIX(ia),(int32_t)D2_F2FIX(ib),
                                (int32_t)D2_F2FIX(ic),(int32_t)D2_F2FIX(id),
                                (int32_t)D2_F2FIX(u0),(int32_t)D2_F2FIX(v0),
                                (uint32_t)cell->w,(uint32_t)cell->h,
                                ((uint32_t)alpha<<24)|0xffffffu,0x80000000u|((uint32_t)afop<<24))) {
        g_cmds++;
        d2_stats.cmds++;
        d2_stats.cmds_affine++;
        d2_stats.px_bbox += (long)bw * bh;
    }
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

/* ---------------- SPC1 sprite geometry constructor ----------------
 * emit_cell_ang's integer half (6 mul16 matrix terms, four-corner bbox, frame
 * and clip-window clipping, u0/v0) runs on the CPU's CFU port when the bitstream
 * provides it. The float half stays here.
 *
 * geom_sw() is the software reference AND the body of the software path, so the
 * self-test compares the hardware against the very code that would otherwise
 * run -- not against a second transcription that could drift. */
typedef struct { int32_t ia, ib, ic, id, u0, v0; int x0, y0, bw, bh; } SpriteGeom;

static int geom_sw(const D2Cell* c, int cx, int cy, int32_t cs, int32_t sn,
                   int32_t sc_fix, int32_t inv_fix, SpriteGeom* g)
{
    int32_t a, b, cc, d;
    int x0f, y0f, x1f, y1f, x0, y0, bw, bh, px, py;
    a  =  mul16(cs, sc_fix); b  = -mul16(sn, sc_fix);
    cc =  mul16(sn, sc_fix); d  =  mul16(cs, sc_fix);
    g->ia = mul16(cs, inv_fix); g->ib = mul16(sn, inv_fix);
    g->ic = -g->ib;             g->id = g->ia;
    px = cx + ((a * (-c->ax) + b * (-c->ay)) >> 16);
    py = cy + ((cc * (-c->ax) + d * (-c->ay)) >> 16);
    x0f = x1f = px; y0f = y1f = py;
    px = cx + ((a * (c->w - c->ax) + b * (-c->ay)) >> 16);
    py = cy + ((cc * (c->w - c->ax) + d * (-c->ay)) >> 16);
    if (px < x0f) x0f = px; if (px > x1f) x1f = px;
    if (py < y0f) y0f = py; if (py > y1f) y1f = py;
    px = cx + ((a * (c->w - c->ax) + b * (c->h - c->ay)) >> 16);
    py = cy + ((cc * (c->w - c->ax) + d * (c->h - c->ay)) >> 16);
    if (px < x0f) x0f = px; if (px > x1f) x1f = px;
    if (py < y0f) y0f = py; if (py > y1f) y1f = py;
    px = cx + ((a * (-c->ax) + b * (c->h - c->ay)) >> 16);
    py = cy + ((cc * (-c->ax) + d * (c->h - c->ay)) >> 16);
    if (px < x0f) x0f = px; if (px > x1f) x1f = px;
    if (py < y0f) y0f = py; if (py > y1f) y1f = py;
    x0 = x0f - 1; y0 = y0f - 1; bw = x1f + 2 - x0; bh = y1f + 2 - y0;
    if (x0 < 0) { bw += x0; x0 = 0; }
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
    }
    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return 0;
    g->x0 = x0; g->y0 = y0; g->bw = bw; g->bh = bh;
    g->u0 = (int32_t)(g->ia * (x0 - cx) + g->ib * (y0 - cy) + (c->ax * 65536) + 32768);
    g->v0 = (int32_t)(g->ic * (x0 - cx) + g->id * (y0 - cy) + (c->ay * 65536) + 32768);
    return 1;
}

#ifdef RR_BOARD
/* funct3 = op, funct7 = index; the netlist builds function_id as
   {INSTRUCTION[31:25], INSTRUCTION[14:12]} = {funct7, funct3}. */
#define CFU(f3, f7, a, b) ({ uint32_t _rd; \
    __asm__ volatile(".insn r 0x0b, " #f3 ", " #f7 ", %0, %1, %2" \
                     : "=r"(_rd) : "r"((uint32_t)(a)), "r"((uint32_t)(b))); _rd; })

#ifdef RR_NO_CFU
/* The unified SoC has no CFU port (CustomInstruction=0 by design: the front end
   replaces the scalar geometry accelerator). Probing would execute a custom
   instruction and trap, so the state starts at "unusable" and the bit-exact
   integer geom_sw path is used. */
int spc1_state = 0;
#else
int spc1_state = -1;            /* -1 untested, 0 unusable, 1 usable */
#endif
/* RRBP 微剖析累加器（CLINT ticks，遥测每 60 帧打印均值并清零）。 */
uint32_t g_bp_total, g_bp_geom, g_bp_submit, g_bp_n;
/* 2026-09-28：强制走 geom_sw。实测满池 1013 弹 bullet 段 ~22ms（~22µs/弹），
 * 主因 geom_hw 每弹 12 次 CFU 往返（5 SET + COMPUTE + 6 读，逐次握手停顿）
 * ——接口税现行犯。geom_sw 是它的逐位一致参考实现（spc1_probe 专验 bit-exact），
 * 纯整数路径。置 0 切回 SPC1 对照。 */
int g_geom_sw_force = 1;
static int spc1_cli0 = -0x7fffffff, spc1_cli1 = -0x7fffffff;

static int geom_hw(const D2Cell* c, int cx, int cy, int32_t cs, int32_t sn,
                   int32_t sc_fix, int32_t inv_fix, SpriteGeom* g)
{
    uint32_t p;
    if (g_cli0 != spc1_cli0 || g_cli1 != spc1_cli1) {
        CFU(1, 0, g_cli0, g_cli1);           /* SETCLIP */
        spc1_cli0 = g_cli0; spc1_cli1 = g_cli1;
    }
    CFU(0, 0, cs, sn);                       /* SET cs, sn          */
    CFU(0, 1, sc_fix, inv_fix);              /* SET sc_fix, inv_fix */
    CFU(0, 2, cx, cy);                       /* SET cx, cy          */
    CFU(0, 3, c->w, c->h);                   /* SET w, h            */
    CFU(0, 4, c->ax, c->ay);                 /* SET ax, ay          */
    CFU(2, 0, 0, 0);                         /* COMPUTE             */
    g->ia = (int32_t)CFU(3, 0, 0, 0);
    g->ib = (int32_t)CFU(3, 1, 0, 0);
    g->ic = (int32_t)CFU(3, 2, 0, 0);
    g->id = (int32_t)CFU(3, 3, 0, 0);
    g->u0 = (int32_t)CFU(3, 4, 0, 0);
    g->v0 = (int32_t)CFU(3, 5, 0, 0);
    p = CFU(3, 6, 0, 0); g->x0 = (int16_t)p; g->y0 = (int16_t)(p >> 16);
    p = CFU(3, 7, 0, 0); g->bw = (int16_t)p; g->bh = (int16_t)(p >> 16);
    return (g->bw > 0 && g->bh > 0 && g->bw <= 4096 && g->bh <= 4096);
}

/* One raw dump of the register file, so a mismatch can be read index by index
   instead of inferred from the ten compared fields. The reads are assigned to
   locals in order: a function call's arguments have unspecified evaluation
   order, and the CFU is stateful, so nesting them would corrupt the dump. */
static void spc1_raw(const D2Cell* c, int cx, int cy, int32_t cs, int32_t sn,
                     int32_t sc_fix, int32_t inv_fix)
{
    int32_t r0, r1, r2, r3, r4, r5, r6, r7, c0, c1, c2, s1ia, s1v, busy;
    SpriteGeom sw;
    /* Handshake accounting: dbg_accept increments once per accepted command, and
       a READ samples it before its own increment lands, so two back-to-back
       reads must differ by exactly 1 and the 18-command sequence by 18. */
    c0 = (int32_t)CFU(3, 10, 0, 0);
    c1 = (int32_t)CFU(3, 10, 0, 0);
    CFU(0, 0, cs, sn);
    CFU(0, 1, sc_fix, inv_fix);
    CFU(0, 2, cx, cy);
    CFU(0, 3, c->w, c->h);
    CFU(0, 4, c->ax, c->ay);
    CFU(2, 0, 0, 0);
    r0 = (int32_t)CFU(3, 0, 0, 0); r1 = (int32_t)CFU(3, 1, 0, 0);
    r2 = (int32_t)CFU(3, 2, 0, 0); r3 = (int32_t)CFU(3, 3, 0, 0);
    r4 = (int32_t)CFU(3, 4, 0, 0); r5 = (int32_t)CFU(3, 5, 0, 0);
    r6 = (int32_t)CFU(3, 6, 0, 0); r7 = (int32_t)CFU(3, 7, 0, 0);
    c2 = (int32_t)CFU(3, 10, 0, 0);
    s1ia = (int32_t)CFU(3, 8, 0, 0);
    s1v = (int32_t)CFU(3, 9, 0, 0);
    busy = (int32_t)CFU(3, 11, 0, 0);
    rr_printf("[rr] spc1 raw cs=%d sn=%d hw=%d,%d,%d,%d,%d,%d,%d,%d\n",
              (int)cs, (int)sn, (int)r0, (int)r1, (int)r2, (int)r3,
              (int)r4, (int)r5, (int)(int16_t)r6, (int)(int16_t)r7);
    rr_printf("[rr] spc1 raw2 cs=%d sn=%d ia=%d id=%d acc1=%d acc2=%d s1ia=%d s1v=%d busy=%d\n",
              (int)cs, (int)sn, (int)r0, (int)r3,
              (int)(c1 - c0), (int)(c2 - c1), (int)s1ia, (int)s1v, (int)busy);
    if (geom_sw(c, cx, cy, cs, sn, sc_fix, inv_fix, &sw))
        rr_printf("[rr] spc1 raw sw=(%d,%d,%d,%d,%d,%d,%d,%d)\n",
                  (int)sw.ia, (int)sw.ib, (int)sw.ic, (int)sw.id,
                  (int)sw.u0, (int)sw.v0, sw.x0, sw.y0);
}

/* Signature probe + bit-exact comparison against geom_sw over a spread of
   angles, scales and centres. Runs once; a mismatch disables the fast path.

   Every case prints both sides whether or not it matches, and a rejected
   geometry is reported as such instead of being silently folded into "no
   fast path" -- the first version of this probe returned 0 without saying
   why, which is indistinguishable from a failed signature read. */
static int spc1_probe(void)
{
    static const struct { int ang, scf, inv, cxi, cyi; } t[] = {
        {0,65536,65536,0,0}, {256,65536,65536,37,-19}, {512,98304,43690,320,240},
        {768,32768,131072,320,240}, {1023,65536,65536,600,470}, {128,131072,32768,5,5},
    };
    static const D2Cell cell = { {0}, 0, 24, 17, 3, 11, 1.0f };
    unsigned i;
    int bad = 0;
    rr_printf("[rr] spc1 sig=%08x\n", (unsigned)CFU(3, 15, 0, 0));
    spc1_raw(&cell, 37, -19, d2_cosi(256), d2_sini(256), 65536, 65536);
    spc1_raw(&cell, 37, -19, d2_cosi(0), d2_sini(0), 65536, 65536);
    if (CFU(3, 15, 0, 0) != 0x31504353u) {
        rr_printf("[rr] spc1 sig2 bad\n");
        return 0;
    }
    for (i = 0; i < sizeof(t)/sizeof(t[0]); i++) {
        int32_t cs = d2_cosi(t[i].ang), sn = d2_sini(t[i].ang);
        SpriteGeom hw, sw;
        int okh = geom_hw(&cell, t[i].cxi, t[i].cyi, cs, sn, t[i].scf, t[i].inv, &hw);
        int oks = geom_sw(&cell, t[i].cxi, t[i].cyi, cs, sn, t[i].scf, t[i].inv, &sw);
        /* Both rejecting the same geometry is agreement, not a failure: a
           sprite that lands entirely outside the frame is legitimately
           rejected, and a vector that does so must not disable the fast path. */
        int same = (okh == oks) &&
                   (!okh || (hw.ia == sw.ia && hw.ib == sw.ib && hw.ic == sw.ic &&
                             hw.id == sw.id && hw.u0 == sw.u0 && hw.v0 == sw.v0 &&
                             hw.x0 == sw.x0 && hw.y0 == sw.y0 &&
                             hw.bw == sw.bw && hw.bh == sw.bh));
        rr_printf("[rr] spc1 c%u ang=%d okh=%d oks=%d same=%d\n"
                  "[rr] spc1 c%u hw=(%d,%d,%d,%d,%d,%d,%d,%d,%d,%d)\n"
                  "[rr] spc1 c%u sw=(%d,%d,%d,%d,%d,%d,%d,%d,%d,%d)\n", i, t[i].ang,
                  okh, oks, same, i,
                  (int)hw.ia,(int)hw.ib,(int)hw.ic,(int)hw.id,(int)hw.u0,(int)hw.v0,
                  hw.x0,hw.y0,hw.bw,hw.bh, i,
                  (int)sw.ia,(int)sw.ib,(int)sw.ic,(int)sw.id,(int)sw.u0,(int)sw.v0,
                  sw.x0,sw.y0,sw.bw,sw.bh);
        if (!same) bad = 1;
    }
    return !bad;
}
#endif

/* ---- unified-SoC element fast path -----------------------------------------
 * Hand plain sprites to the GPU front end as 16 B element records: the front end
 * does the affine geometry AND the expansion, so the CPU stops paying
 * geom_sw + the 20-word descriptor build (measured on board: 478 ticks/bullet,
 * 70% of it submission). The picture stays identical because this entry point
 * only ever draws plain quads (no crop/shear/flip), the alpha is quantised to
 * 64 levels through the palette, and the four blend families map exactly onto
 * the engine's op codes. Anything outside those conditions falls through to the
 * existing descriptor path.
 */
#define RRF_BASE   0xf8100000u
#define RRF(o)     (*(volatile uint32_t *)(uintptr_t)(RRF_BASE + 0x800u + (o)))
#define RRF_PAL(i) (*(volatile uint32_t *)(uintptr_t)(RRF_BASE + 0x900u + (i)*4u))
void el_flush(void);   /* used by d2_end_frame and by the frame loop */
/* OFF until the front end's writes are proven to land from this firmware: with
   it on the bullets took the element path but the front end's registers read
   back as 0, so nothing was drawn (see HANDOFF 2026-09-30). */
/* all element-path state lives in DDR scratch: the 12 KiB OCR hot region has
   no room left (it overflowed by 8 B), and these are touched once per sprite. */
int g_el_on __attribute__((section(".ddr_bss"))) = 1;
uint32_t g_el_emitted __attribute__((section(".ddr_bss")));
uint32_t g_el_frames __attribute__((section(".ddr_bss")));
uint32_t g_el_calls __attribute__((section(".ddr_bss")));
uint32_t g_el_slot_max __attribute__((section(".ddr_bss")));
/* 64 entries = 1.3 KiB: must not live in the 12 KiB OCR hot region */
/* 形状按 (addr, 缩放后目标尺寸, 锚点) 索引:纹理步长比例 = 贴图尺寸/目标尺寸,
   随缩放变化,所以必须把尺寸并进键,比例才能按形状预烘(前端不做除法)。 */
static struct { uint32_t addr; int w, h, ax, ay; } el_sh[256] __attribute__((section(".ddr_bss")));
static int el_nsh __attribute__((section(".ddr_bss")));
static int el_ready __attribute__((section(".ddr_bss")));
static uint32_t el_slot __attribute__((section(".ddr_bss")));

__attribute__((section(".text.ddr"))) static void el_init(void)
{
    int f, a, i;
    for (f = 0; f < 4; f++)
        for (a = 0; a < 64; a++)
            RRF_PAL(f * 64 + a) = ((uint32_t)(a * 4) << 24) | 0xffffffu;
    /* 角度表:1024 项 {cos[15:0], sin[15:0]} Q1.15。
       前端 expand 用它算纹理步长(du/dv/ru/rv)与裁剪后的纹理原点。
       **不填的话 cos/sin 全 0 → 步长 0 → 每个像素采同一个纹素:
       精灵要么退化成实心块(采到不透明纹素),要么整块透明(采到透明纹素)
       —— 板上实测弹幕/自机因此完全看不见。** */
    for (i = 0; i < 1024; i++) {
        float th = 6.28318530718f * (float)i / 1024.0f;
        int cc = (int)(cosf(th) * 32768.0f + (cosf(th) >= 0.0f ? 0.5f : -0.5f));
        int ss = (int)(sinf(th) * 32768.0f + (sinf(th) >= 0.0f ? 0.5f : -0.5f));
        if (cc > 32767) cc = 32767; if (cc < -32768) cc = -32768;
        if (ss > 32767) ss = 32767; if (ss < -32768) ss = -32768;
        RRF(0x80) = (uint32_t)i;
        RRF(0x84) = ((uint32_t)(cc & 0xFFFF) << 16) | (uint32_t)(ss & 0xFFFF);
    }
    RRF(0x1c) = 640u << 16; RRF(0x20) = 360u << 16;
    RRF(0x38) = 0;                     /* the per-element op carries the family */
    blit_pre_submit_hook = el_flush;   /* append our elements at the real frame end */
    g_el_on = 1;   /* 2026-10-01 深夜:映射+步长比例已修(见 HANDOFF),
                      描述符经前端 fe 口直推引擎,不再走 AXI 写 DDR。 */
    el_ready = 1;
}
__attribute__((section(".text.ddr"))) static int el_shape(const D2Cell* c, int dw, int dh)
{
    int i, mw, mh;
    uint32_t su, sv;
    for (i = 0; i < el_nsh; i++)
        if (el_sh[i].addr == c->addr && el_sh[i].w == dw && el_sh[i].h == dh &&
            el_sh[i].ax == c->ax && el_sh[i].ay == c->ay) return i;
    if (el_nsh >= 256) return -1;
    /* 映射后的目标尺寸(与 rr_map_box 同一套整数取整):scale_edge(p)=(p*3+3)/4 */
    mw = (dw * 3 + 3) / 4;
    mh = (dh * 3 + 3) / 4;
    if (mw < 1) mw = 1;
    if (mh < 1) mh = 1;
    /* 步长比例 = 贴图尺寸 / 映射后目标尺寸,Q2.14 */
    su = ((uint32_t)c->w * 16384u + (uint32_t)(mw / 2)) / (uint32_t)mw;
    sv = ((uint32_t)c->h * 16384u + (uint32_t)(mh / 2)) / (uint32_t)mh;
    if (su > 65535u) su = 65535u;
    if (sv > 65535u) sv = 65535u;
    i = el_nsh++;
    el_sh[i].addr = c->addr; el_sh[i].w = dw; el_sh[i].h = dh;
    el_sh[i].ax = c->ax; el_sh[i].ay = c->ay;
    RRF(0x60) = (uint32_t)i; RRF(0x64) = c->addr;
    RRF(0x68) = ((uint32_t)c->h << 16) | (uint32_t)c->w;   /* 贴图尺寸(引擎行距) */
    RRF(0x6c) = ((uint32_t)c->ay << 16) | (uint32_t)c->ax; /* 纹理锚点 */
    RRF(0x70) = (sv << 16) | su;                            /* 步长比例 */
    return i;
}
/* 1 = the sprite went through the element path */
__attribute__((section(".text.ddr"))) static int el_emit(const D2Cell* c, int cx, int cy, int ang, int afop, int alpha, int sc_fix)
{
    int sh; uint32_t dw, dh, w3, fam;
    if (!g_el_on || !el_ready) return 0;
    if (afop < AF_BLEND || afop > AF_MAX) return 0;
    if (el_slot >= 1024u) return 0;
    dw = ((uint32_t)c->w * (uint32_t)sc_fix) >> 16;
    dh = ((uint32_t)c->h * (uint32_t)sc_fix) >> 16;
    if (!dw || !dh || dw > 512u || dh > 512u) return 0;
    sh = el_shape(c, (int)dw, (int)dh);
    if (sh < 0) return 0;
    /* 目标矩形走 CPU 路径同一套整数映射(rr_port.c: map_rect / rr_map_box):
       x' = 80 + (x*3+3)/4, y' = (y*3+3)/4 —— 元素路径原来漏了这一步,
       精灵会大 1.33 倍并画到播放区之外(用户实测"弹幕画到画面外")。 */
    {
        int axs = (c->ax * (int)dw) / (int)c->w;
        int ays = (c->ay * (int)dh) / (int)c->h;
        int mx, my, mw, mh;
        rr_map_box(cx - axs, cy - ays, (int)dw, (int)dh, &mx, &my, &mw, &mh);
        if (mw <= 0 || mh <= 0 || mw > 512 || mh > 512) return 0;
        fam = (uint32_t)(afop - AF_BLEND);
        w3 = ((uint32_t)sh << 24) | (((uint32_t)ang & 1023u) << 14)
           | (fam << 12)                      /* blend family -> descriptor add word */
           | (1u << 8)                        /* valid */
           | (1u << 11)                       /* STATIC: {my,mx} carries the size */
           | (fam * 64u + (uint32_t)(alpha >> 2));
        RRF(0x40) = el_slot;
        /* 前端算 dst = 送进去的坐标 - 形状锚点,这里加回锚点让它抵消 */
        RRF(0x44) = (uint32_t)(mx + c->ax) << 16;
        RRF(0x48) = (uint32_t)(my + c->ay) << 16;
        RRF(0x4c) = ((uint32_t)mh << 16) | (uint32_t)mw;
        RRF(0x50) = w3;
    }
    el_slot++; g_el_emitted++;
    return 1;
}
/* frame end: expand this frame's elements into the same DDR ring the CPU feeds */
__attribute__((section(".text.ddr"))) void el_flush(void)
{
    g_el_calls++;                      /* diagnostic: is the frame end reached? */
    if (el_slot > g_el_slot_max) g_el_slot_max = el_slot;
    /* 目标帧缓冲必须每帧都更新:原来放在下面那个"无元素就 return"之后,
       帧间轮换(双/三缓冲)时前端会拿着上一帧的缓冲地址画 → 元素整体错位。
       板上实测 g_fb=0x400000 而 cfg_fb 还停在 0x200000。 */
    if (el_ready) RRF(0x24) = g_fb;
    if (!g_el_on || !el_ready || !el_slot) return;
    RRF(0x08) = el_slot;
    /* z-order 由 Kit 层 blit_frame_submit 在调本钩子前发布 tail 保证
       (见 hw.c:sync_cache + B(0xb4)=r_submitted)。 */
    RRF(0x2c) = 2u;                            /* expand:描述符走 BRAM 队列直推引擎 */
    while (!(RRF(0x04) & (1u << 10))) { }
    /* 描述符不进 ring:r_submitted 只归 CPU 路径,元素不再消耗 ring 槽位 */
    g_el_frames++;
    el_slot = 0;
}

static void emit_cell_ang(const D2Cell* c, float sx, float sy, int ang, float scale,
                          int alpha, int afop)
{
    int cx, cy, sc_fix, inv_fix;
    int32_t cs, sn;
#ifdef RR_BULLET_PROF
    uint32_t _ta = d2_tick();
#endif
    if (!c || scale == 0.0f) return;
    g_n_ec++;
    if (scale > 8.0f || scale < -8.0f) {   /* 极端缩放退回浮点路径 */
        emit_cell(c, sx, sy, d2_cosf(ang) * scale, -d2_sinf(ang) * scale,
                  d2_sinf(ang) * scale, d2_cosf(ang) * scale, alpha, afop, -1);
        return;
    }
    ang &= 1023;
    cs = d2_cosi(ang); sn = d2_sini(ang);
    sc_fix  = (int)(scale * 65536.0f);
    inv_fix = (int)(65536.0f / scale);
    cx = (int)(sx + (sx < 0 ? -0.5f : 0.5f));
    cy = (int)(sy + (sy < 0 ? -0.5f : 0.5f));
    if (!el_ready) el_init();
    if (el_emit(c, cx, cy, ang, afop, alpha, sc_fix)) return;
    {   SpriteGeom g;
        int ok;
        /* RRBP 微剖析（2026-09-28）：total = 几何 + 提交 + 前置（裁剪/查表/浮点）。
         * 满池实测 bullet 段 ~22-28µs/弹而列表+SW 几何都无效——用三分量定位。 */
        uint32_t bp0 = blit2_hal_tick();
#ifdef RR_BOARD
        if (spc1_state < 0) {
            spc1_state = spc1_probe();
            rr_printf("[rr] spc1=%d geom_sw_force=%d\n", spc1_state, g_geom_sw_force);
        }
        ok = (spc1_state && !g_geom_sw_force)
             ? geom_hw(c, cx, cy, cs, sn, sc_fix, inv_fix, &g)
             : geom_sw(c, cx, cy, cs, sn, sc_fix, inv_fix, &g);
#else
        ok = geom_sw(c, cx, cy, cs, sn, sc_fix, inv_fix, &g);
#endif
        {
            uint32_t bp1 = blit2_hal_tick();
            if (!ok) return;
            /* 直接提交：省掉 20 字描述符的写内存再读回 */
            if(rr_submit_affine(c->addr,g_fb+(uint32_t)g.y0*FB_STRIDE+(uint32_t)g.x0*4u,
                                (uint32_t)g.bw,(uint32_t)g.bh,FB_STRIDE,
                                g.ia,g.ib,g.ic,g.id,g.u0,g.v0,(uint32_t)c->w,(uint32_t)c->h,
                                ((uint32_t)alpha<<24)|0xffffffu,0x80000000u|((uint32_t)afop<<24))){
                g_cmds++;
                d2_stats.cmds++;
                d2_stats.cmds_affine++;
                d2_stats.px_bbox += (long)g.bw * g.bh;
            }
            {
                uint32_t bp2 = blit2_hal_tick();
                g_bp_total += bp2 - bp0; g_bp_geom += bp1 - bp0;
                g_bp_submit += bp2 - bp1; g_bp_n++;
            }
        }
    }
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
    int x0f, y0f, x1f2, y1f2, x0, y0, bw, bh;
    int px, py, ux, uy;
    /* 四角用标量逐个算，不建数组：数组会把整个函数推进 128 B 栈帧（12 个
       callee-saved 寄存器 + 4 个数组），而 OCR 栈的访问代价远高于 DDR ——
       上一轮把描述符从栈搬到 .ddr_bss 就快了近一倍。此处同样按原来的整数
       表达式逐角展开，结果逐位不变。 */
    int cx = (int)((cxf + 32768) >> 16), cy = (int)((cyf + 32768) >> 16);
    a  = -uyf;
    b  = mul16(uxf, kf);
    cc =  uxf;
    d  = mul16(uyf, kf);
    ia = -uyf; ib = uxf;
    ic = mul16(uxf, invkf); id = mul16(uyf, invkf);
#define SEG_CORNER(UX, UY) do {                                   \
        ux = (UX); uy = (UY);                                     \
        px = cx + (int)(((int64_t)a * ux + (int64_t)b * uy) >> 16);   \
        py = cy + (int)(((int64_t)cc * ux + (int64_t)d * uy) >> 16);  \
        if (px < x0f) x0f = px; if (px > x1f2) x1f2 = px;         \
        if (py < y0f) y0f = py; if (py > y1f2) y1f2 = py;         \
    } while (0)
    ux = -c->ax;       uy = -c->ay;
    px = cx + (int)(((int64_t)a * ux + (int64_t)b * uy) >> 16);
    py = cy + (int)(((int64_t)cc * ux + (int64_t)d * uy) >> 16);
    x0f = x1f2 = px; y0f = y1f2 = py;
    SEG_CORNER(c->w - c->ax, -c->ay);
    SEG_CORNER(c->w - c->ax, c->h - c->ay);
    SEG_CORNER(-c->ax, c->h - c->ay);
#undef SEG_CORNER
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
    {   /* 直接提交：碎片/线段路径每帧几百条，省掉描述符往返最值钱 */
        int32_t u0f=(int32_t)((int64_t)ia * (x0 - cx) + (int64_t)ib * (y0 - cy) + ((int32_t)c->ax * 65536) + 32768);
        int32_t v0f=(int32_t)((int64_t)ic * (x0 - cx) + (int64_t)id * (y0 - cy) + ((int32_t)c->ay * 65536) + 32768);
        if(rr_submit_affine(c->addr,g_fb+(uint32_t)y0*FB_STRIDE+(uint32_t)x0*4u,
                            (uint32_t)bw,(uint32_t)bh,FB_STRIDE,
                            ia,ib,ic,id,u0f,v0f,(uint32_t)c->w,(uint32_t)c->h,
                            ((uint32_t)alpha<<24)|0xffffffu,0x80000000u|((uint32_t)AF_ADD<<24))){
            g_cmds++;
            d2_stats.cmds++;
            d2_stats.cmds_affine++;
            d2_stats.px_bbox += (long)bw * bh;
        }
    }
}

#ifdef RR_LINE_SPLIT
/* 线段路径分段计时（抽样 1/16，CLINT tick）：
   g_lt1 = 转换+开方，g_lt2 = 3 次除法，g_lt3 = 包围盒+描述符+提交。 */
uint32_t g_lt1,g_lt2,g_lt3,g_ln;
#endif
static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)
{
    float dx, dy;
    int nseg, i;
    int32_t x1f, y1f, x2f, y2f, dxf, dyf, Lf, uxf, uyf, kf, invkf;
    int Lpx;
#ifdef RR_LINE_SPLIT
    int smp; uint32_t tA=0,tB=0,tC=0,tD=0;
#endif
    g_n_line++;
    if (!c) return;
#ifdef RR_LINE_SPLIT
    smp=((g_n_line&15u)==0u);
    if(smp)tA=blit2_hal_tick();
#endif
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
#ifdef RR_LEGACY_LINEMATH
        Lf = (int32_t)rr_isqrt64((uint64_t)ls);          /* 旧：位循环开方 */
#else
        Lf = (int32_t)d2_isqrt64((uint64_t)ls);          /* s16.16 长度 */
#endif
    }
    if (Lf < 32768) return;                              /* < 0.5 px：与原 L<0.5 同义 */
    Lpx = (int)(Lf >> 16);
#ifdef RR_LINE_SPLIT
    if(smp)tB=blit2_hal_tick();
#endif
    {   /* ux,uy = d/L；k = L/D2_PX；invk = D2_PX/L —— 整条线只做 3 次整数除法 */
#ifdef RR_LEGACY_LINEMATH
        {   /* 旧：4 次 __divdi3 */
            int32_t dpf = (int32_t)(D2_PX * 65536.0f);
            uxf = (int32_t)(((int64_t)dxf * 65536) / Lf);
            uyf = (int32_t)(((int64_t)dyf * 65536) / Lf);
            kf = (int32_t)(((int64_t)Lf << 16) / dpf);
            invkf = (int32_t)(((int64_t)dpf << 16) / Lf);
        }
#else
        uxf = d2_div_d((double)dxf * 65536.0, Lf);
        uyf = d2_div_d((double)dyf * 65536.0, Lf);
        /* 必须用除法而不是"乘倒数"：Lf 恰为 D2_PX_FIX 的整数倍时（如 Lf=dpf
           ⇒ kf=65536），两次舍入的乘积会落到 65535.999… 而截断成 65535，
           包围盒随之少 1 像素。除法在整数结果上是精确的（见 rr_fastmath.h）。 */
        kf = d2_div_d((double)Lf * 65536.0, D2_PX_FIX);
        invkf = d2_div_d(D2_PX_FIX_65536, Lf);
#endif
#ifdef RR_LINEMATH_CHECK
        {   /* 同一次运行内直接比对整数实现，定位任何一位差异 */
            int32_t dpf = (int32_t)(D2_PX * 65536.0f);
            int64_t ls2 = (int64_t)dxf * dxf + (int64_t)dyf * dyf;
            int32_t rLf = (int32_t)rr_isqrt64_ref((uint64_t)ls2);
            int32_t ruxf = (int32_t)(((int64_t)dxf * 65536) / Lf);
            int32_t ruyf = (int32_t)(((int64_t)dyf * 65536) / Lf);
            int32_t rkf = (int32_t)(((int64_t)Lf << 16) / dpf);
            int32_t rinvkf = (int32_t)(((int64_t)dpf << 16) / Lf);
            if (rLf != Lf || ruxf != uxf || ruyf != uyf || rkf != kf || rinvkf != invkf)
                printf("LINEMATH MISMATCH dxf=%d dyf=%d Lf=%d/%d uxf=%d/%d uyf=%d/%d kf=%d/%d invkf=%d/%d\n",
                       dxf, dyf, Lf, rLf, uxf, ruxf, uyf, ruyf, kf, rkf, invkf, rinvkf);
        }
#endif
    }
#ifdef RR_LINE_SPLIT
    if(smp)tC=blit2_hal_tick();
#endif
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
#ifdef RR_LINE_SPLIT
        if(smp){tD=blit2_hal_tick();g_lt1+=tB-tA;g_lt2+=tC-tB;g_lt3+=tD-tC;g_ln++;}
#endif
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
#ifdef RR_LINE_SPLIT
    if(smp){tD=blit2_hal_tick();g_lt1+=tB-tA;g_lt2+=tC-tB;g_lt3+=tD-tC;g_ln++;} 
#endif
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
    int x0i = (int)((x0f + 32768) >> 16), y0i = (int)((y0f + 32768) >> 16);
    detf = (int32_t)(((int64_t)axf * byf - (int64_t)bxf * ayf) >> 16);
    if (detf == 0) return;
#ifdef RR_LEGACY_LINEMATH
    inv_det = (int32_t)(((int64_t)1 << 32) / detf);
#else
    inv_det = d2_div_d(4294967296.0, detf);
#endif
#ifdef RR_LINEMATH_CHECK
    {
        int32_t rinv = (int32_t)(((int64_t)1 << 32) / detf);
        if (rinv != inv_det)
            printf("TRIMATH MISMATCH detf=%d inv=%d/%d\n", detf, inv_det, rinv);
    }
#endif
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
    {   /* 直接提交：不再建 20 字描述符（省一次写内存再读回） */
        int32_t u0f=(int32_t)((int64_t)ia * (x0 - x0i) + (int64_t)ib * (y0 - y0i) + ((int32_t)c->ax * 65536) + 32768);
        int32_t v0f=(int32_t)((int64_t)ic * (x0 - x0i) + (int64_t)id * (y0 - y0i) + ((int32_t)c->ay * 65536) + 32768);
        if(rr_submit_affine(c->addr,g_fb+(uint32_t)y0*FB_STRIDE+(uint32_t)x0*4u,
                            (uint32_t)bw,(uint32_t)bh,FB_STRIDE,
                            ia,ib,ic,id,u0f,v0f,(uint32_t)c->w,(uint32_t)c->h,
                            ((uint32_t)alpha<<24)|0xffffffu,0x80000000u|((uint32_t)AF_ADD<<24))){
            g_cmds++;
            d2_stats.cmds++;
            d2_stats.cmds_affine++;
            d2_stats.px_bbox += (long)bw * bh;
        }
    }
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
    {   float sc, pad;
        if (size == 0.0f) return;
        sc = size / c->nominal;
        pad = (float)((c->w > c->h ? c->w : c->h) * (sc < 0 ? -sc : sc)) * 0.75f + 2.0f;
        if (sx < -pad || sx > (float)FB_W + pad || sy < -pad || sy > (float)FB_H + pad) return;
        emit_cell_ang(c, sx, sy, ang, sc, 255, D2_BULLET_AFOP);
    }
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
/* 碎片计数（诊断用）。注意：不要在这里用 rdcycle —— 这颗核执行 rdcycle 会陷入
 * 异常并挂死（实测：加上后进游戏约 1 秒整机静默）。 */
uint32_t g_n_fragdraw2;
#ifdef RR_FRAG_SAMPLE
uint32_t g_t_line_s;    /* 抽样计时：emit_line_c 的 CLINT tick 总和 */
uint32_t g_n_line_s;    /* 抽样次数 */
#endif
void d2_frag(float x, float y, float z, float width, int r, int g, int b, int a,
             int d1, int d2, int cp, int cidx)
{
    g_n_fragcall++;
#ifdef RR_FRAG_PROF
    g_n_fragdraw++;
#endif
    g_n_fragdraw2++;
#ifdef RR_FRAG_NOOP
    /* 诊断：只跑碎片循环 + Q16.48→float + 参数传递，不画。用来把"爆炸帧的
       CPU 成本"拆成"循环/数据读取"和"线段几何"两半。 */
    (void)x;(void)y;(void)z;(void)width;(void)r;(void)g;(void)b;(void)a;
    (void)d1;(void)d2;(void)cp;(void)cidx;
    return;
#endif
    /* frag.c: drawRollLine —— 以 (x,y,z) 为中心、绕 Z 转 d1、长 2*width 的线段 */
    const D2Cell* c = (cp >= 0 && cp < 8) ? g_frag_c[cp][cidx & 1] : NULL;
    float sx, sy, wpx, ex, ey;
    int ang;
    (void)r; (void)g; (void)b; (void)a; (void)d2;
    if (width <= 0.0f) return;             /* 消散末帧：整段退化，原 L<0.5 同义 */
    sx = w2sx(x, z); sy = w2sy(y, z);
    /* 贴图高 ~2px，整条线在屏外就丢 —— 在 sin/cos 与 emit_line 之前 */
    if (sx < -8.0f || sx > (float)FB_W + 8.0f || sy < -8.0f || sy > (float)FB_H + 8.0f) return;
    ang = d1 & 1023;
    wpx = width * D2_PX;
    ex = d2_sinf(ang) * wpx; ey = -d2_cosf(ang) * wpx;
    if (!c) c = g_line_c;                  /* 该配色没预烘就退回白线 */
#ifdef RR_FRAG_SAMPLE
    if ((g_n_fragdraw2 & 7u) == 0u) {          /* 每 8 个抽一个，扰动 1/8 */
        uint32_t t0 = blit2_hal_tick();
        emit_line_c(c, sx - ex, sy - ey, sx + ex, sy + ey, a);
        g_t_line_s += blit2_hal_tick() - t0;
        g_n_line_s++;
    } else
#endif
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
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
    uint32_t color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
#else
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
    uint32_t color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
#endif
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
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
    if(d2_boxq_n<D2_BOXQ_MAX){
        d2_boxq[d2_boxq_n].x=(uint16_t)x0;d2_boxq[d2_boxq_n].y=(uint16_t)y0;
        d2_boxq[d2_boxq_n].w=(uint16_t)w;d2_boxq[d2_boxq_n].h=(uint16_t)h;
        d2_boxq[d2_boxq_n].color=color;d2_boxq_n++;
    }else{
        /* 队列满（正常最多约 331 个：标题界面全部格子 + 两行提示字）时先把已
           排队的矩形画掉、再退回引擎命令：既不丢字也不打乱叠放顺序。 */
        d2_flush_boxes();
        static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
        memset(dd, 0, sizeof(dd));
        dd[0] = BL2_SOLID;
        dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
        dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
        dd[5] = 0; dd[6] = FB_STRIDE;
        dd[7] = color; dd[9] = 255;
        push_cmd(dd);
    }
    d2_stats.cmds++;
    d2_stats.cmds_rect++;
    return;
#else
    memset(dd, 0, sizeof(dd));
    dd[0] = BL2_SOLID;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
    dd[5] = 0; dd[6] = FB_STRIDE;
    dd[7] = color; dd[9] = 255;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_rect++;
#endif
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
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
    memset(dd,0,sizeof(dd));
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
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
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
