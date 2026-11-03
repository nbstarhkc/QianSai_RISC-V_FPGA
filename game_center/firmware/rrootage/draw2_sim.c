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
#ifdef RR_BOARD
#include "atlas_table.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

int sctbl_shared(int i);      /* foe_sim.c 提供（degutil 的 sctbl，需先 init） */
int sctbl_const(int i);       /* 同上表的编译期版本：不依赖 foe_init_tables() */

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
#define D2_BOXQ_MAX 64u   /* UI bars per frame are a handful; 512*12B was 6KB of ddr_bss */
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
/* 线段发射分级计数（诊断：碎片/线段不可见时定位丢在哪一步） */
uint32_t g_seg_in, g_seg_rej, g_seg_ok, g_seg_fail;
int g_dump_tag, g_dump_n;   /* 描述符 dump（诊断） */
uint32_t g_line_nocell, g_line_cull, g_line_short, g_line_call;
int g_probe_dump_frag, g_probe_dump_line;   /* 旧触发（保留兼容） */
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
/* 旧 d2_sinf 的整数等价：它的 v 选择与 d2_sini 不同（历史实现）。碎片线的
   角度要逐位保持旧行为，不能顺手"修正"成 d2_sini。 */
static inline int32_t d2_sinf_q(int a){int i=a&255,q=(a>>8)&3;int32_t v=(q&1)?g_sinq[i]:g_cosq[i];return (q==2||q==3)?-v:v;}
static inline int32_t mul16(int32_t x, int32_t y) { return (int32_t)(((int64_t)x * y) >> 16); }
/* Preserve the original two's-complement wrap for extreme off-screen
   projections while avoiding signed-overflow UB in host sanitizer builds. */
static inline int32_t wrap_u32(uint32_t v) { return (int32_t)v; }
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
    /* 逐颗缩放用整数：inv_nom = 65536/nominal（Q16） */
    for (i = 0; i < g_ncells; i++)
    {
#ifdef RR_BOARD
        /* atlas.bin保留IEEE元数据格式，整数解码倒数；无浮点运算。 */
        uint32_t bits; int shift; uint64_t mant;
        memcpy(&bits,&g_cells[i].nominal,4);
        mant=(bits&0x7fffffu)|0x800000u;
        shift=166-(int)((bits>>23)&255);
        g_cells[i].inv_nom=(shift>=0 && shift<63)?(int32_t)((1ULL<<shift)/mant):0;
#else
        g_cells[i].inv_nom = (int32_t)(65536.0f / g_cells[i].nominal);
#endif
    }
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
#ifdef RR_BOARD
        /* 复用 foe 的 sctbl（sin*256），板端不再调 libm 的 double sin/cos。
           必须用 sctbl_const：这张表在本函数里烘，而本函数由 d2_cells_finish()
           在 rr_assets_load() 里调用，早于 foe_init_tables() —— 读运行时 sctbl
           会拿到全 0（见 foe_sim.c 的注释）。 */
        g_sinq[i] = sctbl_const(i) << 8;
        g_cosq[i] = sctbl_const((i + 256) & 1023) << 8;
#else
        double a = (double)i * 6.283185307179586476925286766559 / 1024.0;
        double cv = cos(a), sv = sin(a);
        g_cos1024[i] = (float)cv;
        g_sin1024[i] = (float)sv;
        g_cosq[i] = (int32_t)(cv * 65536.0 + (cv < 0 ? -0.5 : 0.5));
        g_sinq[i] = (int32_t)(sv * 65536.0 + (sv < 0 ? -0.5 : 0.5));
#endif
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
    printf("[draw2] atlas: %d cells, DDR used %d KiB\n", N,
           (int)((blit2_alloc(0) - DDR_BASE) / 1024u));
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
/* emit_cell_rs removed: unused, and its cosf/sinf pulled libm double code. */

/* 按"1024 一圈"的整数角度贴图：旋转×均匀缩放。
 * 全程整数（矩阵 s16.16）：正变换查表 × scale，反变换有解析解
 * （M = R(θ)·s 时 det = s²、M⁻¹ = R(θ)/s），所以只需要 1 次浮点除法算 1/s、
 * 几次 float→int；不再有每命令 ~35 次的软浮点库调用。 */
/* 整数缩放版（与 emit_cell_ang 同几何）：scale 已是 Q16。
   1/scale 只在 scale 变化时算一次 —— 同一帧的弹只有几种尺寸。 */
static void emit_cell_ang_fx(const D2Cell* c, int32_t sxq, int32_t syq, int ang,
                             int32_t sc_fix, int alpha, int afop)
{
    static int32_t last_sc, last_inv;
    int cx, cy, inv_fix;
    int32_t cs, sn, a, b, cc, d, ia, ib, ic, id;
    int x0f, y0f, x1f, y1f, x0, y0, bw, bh;
    if (!c || sc_fix == 0) return;
    g_n_ec++;
    ang &= 1023;
    cs = d2_cosi(ang); sn = d2_sini(ang);
    if (sc_fix != last_sc) {
        last_inv = (int32_t)(((int64_t)65536 << 16) / sc_fix);
        last_sc = sc_fix;
    }
    inv_fix = last_inv;
    a  =  mul16(cs, sc_fix); b  = -mul16(sn, sc_fix);
    cc =  mul16(sn, sc_fix); d  =  mul16(cs, sc_fix);
    ia =  mul16(cs, inv_fix); ib =  mul16(sn, inv_fix);
    ic = -ib;                 id = ia;
    cx = sxq >= 0 ? (int)((sxq + 32768) >> 16) : -(int)(((-sxq) + 32768) >> 16);
    cy = syq >= 0 ? (int)((syq + 32768) >> 16) : -(int)(((-syq) + 32768) >> 16);
    {   int px, py;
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
    }
    x0 = x0f - 1; y0 = y0f - 1; bw = x1f + 2 - x0; bh = y1f + 2 - y0;
    if (x0 < 0) { bw += x0; x0 = 0; }
    if (y0 < 0) { bh += y0; y0 = 0; }
    if (x0 + bw > FB_W) bw = FB_W - x0;
    if (y0 + bh > FB_H) bh = FB_H - y0;
    if (g_cli0 > 0 || g_cli1 < FB_W) {
        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }
        if (x0 + bw > g_cli1) bw = g_cli1 - x0;
        if (bw <= 0) return;
    }
    if (bw <= 0 || bh <= 0 || bw > 4096 || bh > 4096) return;
    {
        int32_t u0f=(int32_t)(ia * (x0 - cx) + ib * (y0 - cy) + (c->ax * 65536) + 32768);
        int32_t v0f=(int32_t)(ic * (x0 - cx) + id * (y0 - cy) + (c->ay * 65536) + 32768);
        if(rr_submit_affine(c->addr,g_fb+(uint32_t)y0*FB_STRIDE+(uint32_t)x0*4u,
                            (uint32_t)bw,(uint32_t)bh,FB_STRIDE,
                            ia,ib,ic,id,u0f,v0f,(uint32_t)c->w,(uint32_t)c->h,
                            ((uint32_t)alpha<<24)|0xffffffu,0x80000000u|((uint32_t)afop<<24))){
            g_cmds++;
            d2_stats.cmds++;
            d2_stats.cmds_affine++;
            d2_stats.px_bbox += (long)bw * bh;
        }
    }
}

static void emit_cell_ang(const D2Cell* c, int32_t sxq, int32_t syq, int ang, float scale,
                          int alpha, int afop)
{
    if (!c || scale == 0.0f) return;
    if (scale > 8.0f || scale < -8.0f) {   /* 极端缩放：原浮点路径（几何同样整数化） */
        emit_cell(c, (float)sxq * (1.0f / 65536.0f), (float)syq * (1.0f / 65536.0f),
                  d2_cosf(ang) * scale, -d2_sinf(ang) * scale,
                  d2_sinf(ang) * scale, d2_cosf(ang) * scale, alpha, afop, -1);
        return;
    }
    emit_cell_ang_fx(c, sxq, syq, ang, (int32_t)(scale * 65536.0f), alpha, afop);
}

/* ---------------- 世界 -> 屏幕 ---------------- */
/* 世界->屏幕。z==0 时透视系数 15/(15-0) 恒等于 1.0（精确），可以直接跳过
 * 那次软浮点除法 —— 绝大多数精灵（弹/碎片/翼板/自机）都在 z=0，这一条把
 * 每次投影的浮点库调用砍掉三分之一。 */
static inline float w2sx(float x, float z) { return 320.0f + x * D2_PX * (z == 0.0f ? 1.0f : 15.0f / (15.0f - z)); }
static inline float w2sy(float y, float z) { return 240.0f - y * D2_PX * (z == 0.0f ? 1.0f : 15.0f / (15.0f - z)); }
/* Q16 版本（方案 C）：与上面同式，z==0 走 1.0；z!=0 的透视比也是整数。 */
static inline int32_t w2s_ratio_q(float z)
{
    int32_t zq, den;
    if (z == 0.0f) return 65536;
    zq = (int32_t)(z * 65536.0f);
    den = (15 << 16) - zq;
    if (den <= 0) return 0x40000000;             /* 原版得到 inf/NaN，最终被剔除 */
    return (int32_t)(((int64_t)15 << 32) / den);
}
static inline int32_t w2sx_q(float x, float z)
{
    int32_t rq = w2s_ratio_q(z);
    if (rq == 0x40000000) return rq;
    return (320 << 16) + mul16(mul16((int32_t)(x * 65536.0f), D2_PX_FIX), rq);
}
static inline int32_t w2sy_q(float y, float z)
{
    int32_t rq = w2s_ratio_q(z);
    if (rq == 0x40000000) return rq;
    return (240 << 16) - mul16(mul16((int32_t)(y * 65536.0f), D2_PX_FIX), rq);
}

/* ---- Q16.16 世界坐标版（入参已是 s16.16 世界单位）----
   boss 线框每帧几十次映射，原来是 float 入参 + 每次 (int32_t)(x*65536.0f)；
   直接把世界坐标按 s16.16 传进来，省掉每角两次浮点转换，数值差别 < 1/65536 世界单位。 */
static inline int32_t w2s_ratio_q16(int32_t zq)
{
    int32_t den;
    if (zq == 0) return 65536;
    den = (15 << 16) - zq;
    if (den <= 0) return 0x40000000;
    return (int32_t)(((int64_t)15 << 32) / den);
}
static inline int32_t w2sx_q16(int32_t xq, int32_t zq)
{
    int32_t rq = w2s_ratio_q16(zq);
    if (rq == 0x40000000) return rq;
    return wrap_u32((uint32_t)(320 << 16) + (uint32_t)mul16(mul16(xq, D2_PX_FIX), rq));
}
static inline int32_t w2sy_q16(int32_t yq, int32_t zq)
{
    int32_t rq = w2s_ratio_q16(zq);
    if (rq == 0x40000000) return rq;
    return wrap_u32((uint32_t)(240 << 16) - (uint32_t)mul16(mul16(yq, D2_PX_FIX), rq));
}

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
/* 方案 C M2：线段/碎片按 s16.16 端点发射。旧的浮点版本只留薄包装，
   给 d2_line / d2_emit 等尚未定点化的调用方；碎片热路径直接进这里。 */
static void emit_line_fx(const D2Cell* c, int32_t x1f, int32_t y1f,
                         int32_t x2f, int32_t y2f, int alpha)
{
    int32_t dxf, dyf, Lf, uxf, uyf, kf, invkf;
    int Lpx, nseg, i;
    g_n_line++;
    g_line_call++;
    if (!c) { g_line_nocell++; return; }
    {   /* 出屏剔除：贴图高度方向的 pad 用整数 Q16，和旧浮点版同义 */
        int32_t pad = (int32_t)(c->h + 4) << 16;
        int32_t lo_x = (x1f < x2f ? x1f : x2f) - pad;
        int32_t hi_x = (x1f < x2f ? x2f : x1f) + pad;
        int32_t lo_y = (y1f < y2f ? y1f : y2f) - pad;
        int32_t hi_y = (y1f < y2f ? y2f : y1f) + pad;
        if (hi_x < 0 || lo_x > ((int32_t)FB_W << 16) ||
            hi_y < 0 || lo_y > ((int32_t)FB_H << 16)) { g_line_cull++; return; }
    }
    dxf = x2f - x1f; dyf = y2f - y1f;
    {
        int64_t ls = (int64_t)dxf * dxf + (int64_t)dyf * dyf;
        Lf = (int32_t)d2_isqrt64((uint64_t)ls);
    }
    if (Lf < 32768) { g_line_short++; return; }
    Lpx = (int)(Lf >> 16);
    uxf = d2_div_d((int64_t)dxf * 65536, Lf);
    uyf = d2_div_d((int64_t)dyf * 65536, Lf);
    kf = d2_div_d((int64_t)Lf * 65536, D2_PX_FIX);
    invkf = d2_div_d((int64_t)D2_PX_FIX * 65536, Lf);
    if (rr_diag_nosplit || getenv("RR_LINE_NOSPLIT")) nseg = 1;
    else nseg = Lpx / 48 + 1;
    if (nseg > LINE_SPLIT_MAX) nseg = LINE_SPLIT_MAX;
#ifdef RR_FRAG_PROF
    g_n_seg += (uint32_t)nseg;
#endif
    if (nseg <= 1) {
        emit_seg_i(c, (x1f + x2f) >> 1, (y1f + y2f) >> 1, uxf, uyf, kf, invkf, alpha);
        return;
    }
    {
        int32_t dxs = (int32_t)(((int64_t)dxf) / nseg);
        int32_t dys = (int32_t)(((int64_t)dyf) / nseg);
        int32_t xs = x1f, ys = y1f;
        for (i = 0; i < nseg; i++) {
            int v0 = (int)(((int64_t)i * c->h + nseg / 2) / nseg);
            int v1 = (int)(((int64_t)(i + 1) * c->h + nseg / 2) / nseg);
            int32_t sx1 = xs, sy1 = ys, sx2, sy2;
            int32_t pad = (int32_t)(c->h + 4) << 16;
            D2Cell sub = *c;
            if (i == nseg - 1) { sx2 = x2f; sy2 = y2f; }
            else { xs += dxs; ys += dys; sx2 = xs; sy2 = ys; }
            if (v1 - v0 < 1) v1 = v0 + 1;
            if (v1 > c->h) v1 = c->h;
            if (v0 >= v1) { xs = sx2; ys = sy2; continue; }
            if ((sx1 < -pad && sx2 < -pad) ||
                (sx1 > ((int32_t)FB_W << 16) + pad && sx2 > ((int32_t)FB_W << 16) + pad) ||
                (sy1 < -pad && sy2 < -pad) ||
                (sy1 > ((int32_t)FB_H << 16) + pad && sy2 > ((int32_t)FB_H << 16) + pad)) {
                xs = sx2; ys = sy2; continue;
            }
            sub.addr = c->addr + (uint32_t)v0 * (uint32_t)c->w * 4u;
            sub.ay = c->ay - v0;
            sub.h = v1 - v0;
            emit_seg_i(&sub, (sx1 + sx2) >> 1, (sy1 + sy2) >> 1, uxf, uyf, kf, invkf, alpha);
            xs = sx2; ys = sy2;
        }
    }
}

static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)
{
    emit_line_fx(c, (int32_t)(x1 * 65536.0f), (int32_t)(y1 * 65536.0f),
                 (int32_t)(x2 * 65536.0f), (int32_t)(y2 * 65536.0f), alpha);
}

static void emit_line(float x1, float y1, float x2, float y2, const char* cellname, int alpha)
{
    emit_line_c(d2_cell(cellname), x1, y1, x2, y2, alpha);
}

void d2_line_q(int32_t x1q, int32_t y1q, int32_t z1q,
               int32_t x2q, int32_t y2q, int32_t z2q, int a)
{
    emit_line_fx(g_line_c, w2sx_q16(x1q, z1q), w2sy_q16(y1q, z1q),
                 w2sx_q16(x2q, z2q), w2sy_q16(y2q, z2q), a);
}


void d2_line_part_q(int32_t x1q, int32_t y1q, int32_t z1q,
                    int32_t x2q, int32_t y2q, int32_t z2q, int a, int len)
{
    /* 端点 = p1 + (p2-p1)*len/256，s16.16 下用 64 位中间量 */
    int32_t dx = (int32_t)(((int64_t)(x2q - x1q) * len) / 256);
    int32_t dy = (int32_t)(((int64_t)(y2q - y1q) * len) / 256);
    int32_t dz = (int32_t)(((int64_t)(z2q - z1q) * len) / 256);
    emit_line_fx(g_line_c, w2sx_q16(x1q, z1q), w2sy_q16(y1q, z1q),
                 w2sx_q16(x1q + dx, z1q + dz), w2sy_q16(y1q + dy, z1q + dz), a);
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
    inv_det = d2_div_d((int64_t)1 << 32, detf);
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
/* 翼板使用Q16端点，矩阵中间量保留64位。 */
void d2_square_q(int32_t x1q,int32_t y1q,int32_t z1q,int32_t x2q,int32_t y2q,int32_t z2q,
 int32_t x3q,int32_t y3q,int32_t z3q,int32_t x4q,int32_t y4q,int32_t z4q)
{
 const D2Cell* tri=g_tri_c;
 int32_t vx[4],vy[4]; int i;
 g_n_sq++; if(!tri)return;
 vx[0]=w2sx_q16(x1q,z1q);vy[0]=w2sy_q16(y1q,z1q);
 vx[1]=w2sx_q16(x2q,z2q);vy[1]=w2sy_q16(y2q,z2q);
 vx[2]=w2sx_q16(x3q,z3q);vy[2]=w2sy_q16(y3q,z3q);
 vx[3]=w2sx_q16(x4q,z4q);vy[3]=w2sy_q16(y4q,z4q);
 for(i=0;i<2;i++)emit_tri_i(tri,vx[0],vy[0],mul16(vx[i+1]-vx[0],g_inv_dpx),
 mul16(vy[i+1]-vy[0],g_inv_dpx),mul16(vx[i+2]-vx[0],g_inv_dpx),mul16(vy[i+2]-vy[0],g_inv_dpx),64);
}

#if defined(RR_BOSS_PROJECT_FAST) && RR_BOSS_PROJECT_FAST
void d2_boss_edge_q(D2BossEdge* edge, const int32_t xyz[6], int alpha)
{
    /* Keep the original two-stage mul16 and projection sentinel semantics. */
    edge->sx1 = w2sx_q16(xyz[0], xyz[2]);
    edge->sy1 = w2sy_q16(xyz[1], xyz[2]);
    edge->sx2 = w2sx_q16(xyz[3], xyz[5]);
    edge->sy2 = w2sy_q16(xyz[4], xyz[5]);
    emit_line_fx(g_line_c, edge->sx1, edge->sy1, edge->sx2, edge->sy2, alpha);
}

void d2_boss_square_q(const D2BossEdge* edge, const int32_t corners[6])
{
    const D2Cell* tri = g_tri_c;
    int32_t vx[4], vy[4];
    int i;
    g_n_sq++; if (!tri) return;
    /* draw_wing passes endpoint 2 first, endpoint 1 second. */
    vx[0] = edge->sx2; vy[0] = edge->sy2;
    vx[1] = edge->sx1; vy[1] = edge->sy1;
    vx[2] = w2sx_q16(corners[0], corners[2]);
    vy[2] = w2sy_q16(corners[1], corners[2]);
    vx[3] = w2sx_q16(corners[3], corners[5]);
    vy[3] = w2sy_q16(corners[4], corners[5]);
    for (i = 0; i < 2; i++)
        emit_tri_i(tri, vx[0], vy[0],
                   mul16(vx[i+1]-vx[0], g_inv_dpx), mul16(vy[i+1]-vy[0], g_inv_dpx),
                   mul16(vx[i+2]-vx[0], g_inv_dpx), mul16(vy[i+2]-vy[0], g_inv_dpx), 64);
}
#endif

void d2_star_q(int f, int32_t wxq, int32_t wyq, int32_t wzq, int alpha, int32_t sizeq)
{
    const D2Cell* c = g_star_c[f ? 1 : 0];
    if (!c) return;
    /* scale = 2*size/nominal（整数）；alpha 与原版同样钳到 0..255 */
    emit_cell_ang_fx(c, w2sx_q16(wxq, wzq), w2sy_q16(wyq, wzq), 0,
                     mul16(sizeq, c->inv_nom) * 2,
                     alpha < 0 ? 0 : (alpha > 255 ? 255 : alpha), AF_ADD);
}

void d2_core_q(int32_t wxq, int32_t wyq, int cnt, int r, int g, int b)
{
    /* 中心方块 + 四环；环的垂直偏移是常数（(0.5-0.2i)*D2_PX，Q16） */
    static const int32_t off[4] = { 1265742, 759445, 253148, -253148 };
    int32_t sxq = w2sx_q16(wxq, 0), syq = w2sy_q16(wyq, 0);
    int i;
    int dmg = !(r == 240 && g == 240 && b == 120);
    emit_cell_ang_fx(g_core_c[dmg ? 1 : 0], sxq, syq, 0, 65536, 255, AF_ADD);
    for (i = 0; i < 4; i++) {
        int d1 = (cnt * (4 + i)) & 1023;
        int d2v = (sctbl_shared((cnt * (5 + i)) & 1023) / 4) & 1023;
        int frame = (d2v / 256) % 4;
        emit_cell_ang_fx(g_ring_c[frame][dmg ? 1 : 0], sxq, syq + off[i], d1, 65536, 255, AF_ADD);
    }
}

void d2_shape_q(int32_t wxq, int32_t wyq, int32_t sizeq, int d, int cnt, int type, int colorIdx)
{
    const D2Cell* c;
    int32_t sxq = w2sx_q16(wxq, 0), syq = w2sy_q16(wyq, 0);
    int sx = sxq >> 16, sy = syq >> 16;
    int ci = (colorIdx & 3);
    int ang;
    switch (type) {
    case 0: case 2: case 5: ang = d & 1023; break;
    case 1: ang = (cnt * 23) & 1023; break;
    case 3: ang = (cnt * 37) & 1023; break;
    case 4: ang = (cnt * 53) & 1023; break;
    default: ang = (cnt * 13) & 1023; break;
    }
    if (type < 0 || type > 7) return;
    c = g_bullet_c[type][ci];
    if (!c) return;
    if (sizeq == 0) return;
    {   /* 出屏剔除：pad = max(w,h)*|scale|*0.75 + 2（整数） */
        int32_t m = (int32_t)((c->w > c->h ? c->w : c->h) << 16);
        int32_t sc = mul16(sizeq, c->inv_nom);
        int32_t pad = mul16(m, sc < 0 ? -sc : sc);
        pad = pad / 4 * 3 + (2 << 16); pad >>= 16;
        if (sx < -pad || sx > FB_W + pad || sy < -pad || sy > FB_H + pad) return;
        emit_cell_ang_fx(c, sxq, syq, ang, sc, 255, D2_BULLET_AFOP);
    }
}


void d2_laser_q(int32_t x, int32_t y, int32_t width, int32_t height,
              int c0, int c1, int c2, int c3, int cnt, int t)
{
    int h = (c0 / 32) % 8;
    int32_t sxq = w2sx_q16(x, 0), syq = w2sy_q16(y, 0);
    (void)width; (void)height; (void)c1; (void)c2; (void)c3; (void)cnt;
    emit_cell_ang_fx(g_laser_c[t % 3][h], sxq, syq, 0, 65536, 255, AF_ADD);
}

void d2_ship_shape_q(int32_t x, int32_t y, int d, int inv)
{
    int32_t sxq = w2sx_q16(x, 0), syq = w2sy_q16(y, 0);
    if (inv) { emit_cell_ang_fx(g_ship_inv_c, sxq, syq, 0, 65536, 255, AF_ADD); return; }
    {
        int phase = (d / 2880) % 4;
        if (phase < 0) phase += 4;
        emit_cell_ang_fx(g_ship_c[phase], sxq, syq, 0, 65536, 255, AF_ADD);
    }
}

/* screen.c: drawShot —— IKA/GW 的自机弹。原版是 ±width × ±height 的四边形
 * （两条边 + 渐变填充），这里换成图集的 shot_c* 精灵：按弹的高度定尺寸（2*height
 * 是原版四边形的全高），旋转 d。 */
void d2_shot_q(int32_t wxq, int32_t wyq, int ang, int color, int32_t hq)
{
    const D2Cell* c = g_shot_c[color % 3];
    if (!c) return;
    /* scale = 2*height/nominal（整数） */
    emit_cell_ang_fx(c, w2sx_q16(wxq, 0), w2sy_q16(wyq, 0), ang,
                     mul16(hq, c->inv_nom) * 2, 240, AF_ADD);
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
void d2_frag_q(int32_t wxq, int32_t wyq, int32_t wzq, int32_t wq, int a,
               int d1, int d2, int cp, int cidx)
{
    const D2Cell* c = (cp >= 0 && cp < 8) ? g_frag_c[cp][cidx & 1] : NULL;
    int32_t sxq, syq, wpxq, exq, eyq;
    int ang;
    (void)a; (void)d2;
    g_n_fragcall++;
#ifdef RR_FRAG_PROF
    g_n_fragdraw++;
#endif
    g_n_fragdraw2++;
#ifdef RR_FRAG_NOOP
    (void)wxq;(void)wyq;(void)wzq;(void)wq;
    (void)d1;(void)d2;(void)cp;(void)cidx;
    return;
#endif
    if (wq <= 0) return;                   /* 消散末帧：整段退化，原 L<0.5 同义 */
    {   /* 世界->屏幕（Q16）：入参已是 s16.16，直接用 */
        sxq = w2sx_q16(wxq, wzq);
        syq = w2sy_q16(wyq, wzq);
        if (sxq == 0x40000000) return;     /* 原版 inf/NaN，最终也是丢弃 */
    }
    if (sxq < -(8 << 16) || sxq > ((FB_W + 8) << 16) ||
        syq < -(8 << 16) || syq > ((FB_H + 8) << 16)) return;
    ang = d1 & 1023;
    wpxq = mul16(wq, D2_PX_FIX);
    exq = mul16(d2_sinf_q(ang), wpxq);
    eyq = -mul16(d2_cosi(ang), wpxq);
    if (!c) c = g_line_c;                  /* 该配色没预烘就退回白线 */
#ifdef RR_FRAG_SAMPLE
    if ((g_n_fragdraw2 & 7u) == 0u) {          /* 每 8 个抽一个，扰动 1/8 */
        uint32_t t0 = blit2_hal_tick();
        emit_line_fx(c, sxq - exq, syq - eyq, sxq + exq, syq + eyq, a);
        g_t_line_s += blit2_hal_tick() - t0;
        g_n_line_s++;
    } else
#endif
    emit_line_fx(c, sxq - exq, syq - eyq, sxq + exq, syq + eyq, a);
}

/* rr.c drawTitleBoard：把 title 贴图铺到 (350,78)-(470,114) 那块矩形。 */
void d2_title_logo(int x0, int y0, int x1, int y1)
{
    const D2Cell* c = d2_cell("title");
    int dx=x1-x0,dy=y1-y0,bx=x0-1,by=y0-1,bw=dx+3,bh=dy+3;
    int32_t ia,id,u,v;
    if (!c || c->w<=0 || c->h<=0 || dx<=0 || dy<=0) return;
    { int64_t xn=(int64_t)(x0+x1)*c->w-(int64_t)2*dx*c->ax;
      int64_t yn=(int64_t)(y0+y1)*c->h-(int64_t)2*dy*c->ay;
      int64_t xd=2*c->w,yd=2*c->h;
      bx=(int)(xn/xd-(xn%xd<0))-1;by=(int)(yn/yd-(yn%yd<0))-1;
      xn+=(int64_t)2*dx*c->w;yn+=(int64_t)2*dy*c->h;
      bw=(int)(xn/xd+(xn%xd>0))+2-bx;bh=(int)(yn/yd+(yn%yd>0))+2-by; }
    if(bx<0){bw+=bx;bx=0;} if(by<0){bh+=by;by=0;}
    if(bx+bw>FB_W)bw=FB_W-bx;if(by+bh>FB_H)bh=FB_H-by;
    if(bx<g_cli0){bw-=g_cli0-bx;bx=g_cli0;}if(bx+bw>g_cli1)bw=g_cli1-bx;
    if(bw<=0 || bh<=0)return;
    ia=(int32_t)((int64_t)c->w*65536/dx);id=(int32_t)((int64_t)c->h*65536/dy);
    u=(int32_t)((int64_t)c->w*(2*bx-x0-x1)*32768/dx)+(c->ax*65536)+32768;
    v=(int32_t)((int64_t)c->h*(2*by-y0-y1)*32768/dy)+(c->ay*65536)+32768;
    g_n_ec++;
    if(rr_submit_affine(c->addr,g_fb+(uint32_t)by*FB_STRIDE+(uint32_t)bx*4u,bw,bh,FB_STRIDE,
       ia,0,0,id,u,v,c->w,c->h,0xffffffffu,0x80000000u|((uint32_t)AF_ADD<<24))){
       g_cmds++;d2_stats.cmds++;d2_stats.cmds_affine++;d2_stats.px_bbox+=(long)bw*bh;}

}

/* 整数版：x/y 是中心，w/h 是半宽半高（与浮点版 (int)(x-width) 同义）。
   HUD 点阵字走这条，避免为了一个矩形调用进软浮点。 */
void d2_box_core(int x0, int y0, int w, int h, int r, int g, int b)
{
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

void d2_box_q(int32_t x, int32_t y, int32_t width, int32_t height, int r, int g, int b)
{
    d2_box_core((x-width)/65536, (y-height)/65536, width/32768, height/32768, r,g,b);
}

void d2_box_i(int x, int y, int w, int h, int r, int g, int b)
{
    d2_box_core(x - w, y - h, 2 * w, 2 * h, r, g, b);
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
static int32_t g_bg_uhalf, g_bg_vhalf;   /* 半像素 = 多少 texel，Q16 */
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
    dd[10] = (uint32_t)g_bg_uhalf;
    dd[13] = (uint32_t)g_bg_vhalf;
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

void d2_bg_plane_tile_q(uint32_t tile, int ang, int32_t phxq, int32_t phyq,
                        int32_t cellwq, int32_t cellhq, int x0, int y0, int w, int h,
                        uint32_t key)
{
    static uint32_t dd[20] __attribute__((section(".ddr_bss"),aligned(64)));
    const int32_t s_q = mul16(D2_PX_FIX, 39322);            /* s_ = D2_PX*0.6，Q16 */
    int32_t cs = d2_cosi(ang), sn = d2_sini(ang);
    int32_t kx = (int32_t)(((int64_t)64 << 32) / cellwq);   /* 64/cell_w，Q16 */
    int32_t ky = (int32_t)(((int64_t)32 << 32) / cellhq);   /* 32/cell_h，Q16 */
    int32_t inv_s = (int32_t)(((int64_t)1 << 32) / s_q);    /* 1/s_，Q16 */
    int32_t m00, m01, m10, m11, u0, v0;
    g_bg_uhalf = (int32_t)(((int64_t)kx * 32768) / s_q);
    g_bg_vhalf = (int32_t)(((int64_t)ky * 32768) / s_q);
    m00 =  mul16(mul16(kx, cs), inv_s);
    m01 = -mul16(mul16(kx, sn), inv_s);
    m10 = -mul16(mul16(ky, sn), inv_s);
    m11 = -mul16(mul16(ky, cs), inv_s);
    u0 = mul16(m00, -(320 << 16)) + mul16(m01, -(240 << 16)) - mul16(kx, phxq) + 32768
       + mul16(m00, x0 << 16) + mul16(m01, y0 << 16);
    v0 = mul16(m10, -(320 << 16)) + mul16(m11, -(240 << 16)) - mul16(ky, phyq) + 32768
       + mul16(m10, x0 << 16) + mul16(m11, y0 << 16);
    dd[0] = BL2_AFFINE;
    dd[1] = tile;
    dd[2] = g_fb + (uint32_t)y0 * FB_STRIDE + (uint32_t)x0 * 4u;
    dd[3] = (uint32_t)w; dd[4] = (uint32_t)h;
    dd[5] = 64u * 4u; dd[6] = FB_STRIDE;
    dd[7] = 0; dd[8] = key; dd[9] = 255u;
    dd[10] = (uint32_t)m00; dd[11] = (uint32_t)m01;
    dd[12] = (uint32_t)m10; dd[13] = (uint32_t)m11;
    dd[14] = (uint32_t)u0;  dd[15] = (uint32_t)v0;
    dd[16] = 64u; dd[17] = 32u;
    dd[18] = AF_BLEND; dd[19] = 1u | 2u;
    memcpy(g_bg_audit_desc[g_bg_audit_count++ % 3], dd, sizeof(dd));
    if(g_bg_collect) return;
    push_cmd(dd);
    d2_stats.cmds++;
    d2_stats.cmds_affine++;
    d2_stats.px_bbox += (long)w * h;
}
