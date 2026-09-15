/* smoke_main.c — 引擎烟测 app（上板第一步：证明"游戏→命令→引擎→屏幕"这条链通了）
 *
 * 画什么：
 *   1) 整屏 SOLID 清屏（原版 glClear）
 *   2) 一排不同颜色的 SOLID 方块（rect op1）
 *   3) 一张自建 8x8 贴图，用 affine(op7) 摆 6 个姿态：0/30/90/180 度 + 放大 2x，证明旋转缩放
 *   4) 一张带 alpha 的贴图，走 ADD(op5) 叠在背景上（rRootage 观感的来源）
 * 只依赖 blit2 驱动；素材在 DDR 现场生成，不占 app 体积。
 */
#include "blit2.h"

#ifndef SMOKE_DESC_BASE
#define SMOKE_DESC_BASE 0x00360000u     /* 描述符环：FB1 之后（FB1 结束于 0x35C000） */
#endif
#ifndef SMOKE_ASSET_BASE
#define SMOKE_ASSET_BASE 0x003C0000u    /* 素材区：在 16 MiB DMA 窗口内且不与 FB 重叠 */
#endif

static uint32_t g_tex_white;    /* 8x8 不透明白（带一列红做朝向标记） */
static uint32_t g_tex_glow;     /* 8x8 中心亮、边缘 alpha 衰减（给 ADD 用） */

#define SMK_CLEAR 0xFF0D0F12u   /* 底色：画的东西和回读校验都用同一个值 */
#define SMK_RECT0 0xFF208040u   /* 第 0 个实色块：(0x20,0x80,0x40) */
#define SMK_WHITE 0xFFE0E0E0u

/* ---- 板端自检：把"命令确实被执行了"变成串口上的硬证据 ----
 * 上位机看不到屏幕时，只能靠回读：引擎寄存器（ID/done/pixels/error）+ DDR 里
 * 的像素值。PC 构建（SMOKE_PC_BUILD）没有 UART，整段自动消失。 */
#ifdef SMOKE_BOARD
#include "soc.h"
#define SMK_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define SMK_PX(a)  (*(volatile uint32_t *)(uintptr_t)(a))

static void smk_putc(char c)
{
    while (((SMK_REG(SYSTEM_UART_0_IO_CTRL + 4u) >> 16) & 0xffu) == 0u) { }
    SMK_REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)(uint8_t)c;
}
static void smk_puts(const char *s) { while (*s) smk_putc(*s++); }
static void smk_hex(uint32_t v)
{
    int n;
    for (n = 28; n >= 0; n -= 4) smk_putc("0123456789abcdef"[(v >> n) & 15u]);
}
static void smk_kv(const char *k, uint32_t v) { smk_puts(k); smk_puts("="); smk_hex(v); smk_puts(" "); }

/* 分步进度：上板时"没输出"要能区分是 UART 没起来、APB 读挂住、还是队列不通，
 * 所以每过一个阶段就吐一行寄存器快照。 */
static void smk_step(const char *tag)
{
    smk_puts("\r\n[SMOKE] ");
    smk_puts(tag);
    smk_puts(" id="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_ID));
    smk_puts(" st="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_STATUS));
    smk_puts(" ec="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_ERRCODE));
    smk_puts(" done="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_DESC_DONE));
    smk_puts(" idx="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_DESC_IDX));
    smk_puts(" cy="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_CYCLES));
    smk_puts(" px="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_PIXELS));
}

static int smoke_verify(void)
{
    uint32_t id = SMK_REG(BLIT2_APB_BASE + BL2_ID);
    uint32_t st = SMK_REG(BLIT2_APB_BASE + BL2_STATUS);
    uint32_t ec = SMK_REG(BLIT2_APB_BASE + BL2_ERRCODE);
    uint32_t dn = SMK_REG(BLIT2_APB_BASE + BL2_DESC_DONE);
    uint32_t px_cnt = SMK_REG(BLIT2_APB_BASE + BL2_PIXELS);
    uint32_t sc = SMK_REG(SCANOUT_APB_BASE + SC_STATUS);
    uint32_t fr = SMK_REG(SCANOUT_APB_BASE + SC_FRAMES);
    uint32_t p_corner = SMK_PX(FB0_BASE);
    uint32_t p_rect0 = SMK_PX(FB0_BASE + 305u * FB_STRIDE + 45u * 4u);
    uint32_t p_miss = SMK_PX(FB0_BASE + 305u * FB_STRIDE + 105u * 4u);  /* 色块之间的空挡 */
    uint32_t p_spin = SMK_PX(FB0_BASE + 180u * FB_STRIDE + 90u * 4u);
    uint32_t p_glow = SMK_PX(FB0_BASE + 340u * FB_STRIDE + 240u * 4u);
    int ok = 1;

    smk_puts("\r\n[SMOKE] ");
    smk_kv("id", id); smk_kv("st", st); smk_kv("ec", ec);
    smk_kv("done", dn); smk_kv("px", px_cnt);
    smk_kv("sc", sc); smk_kv("frames", fr);
    smk_puts("\r\n[SMOKE] ");
    smk_kv("corner", p_corner); smk_kv("rect0", p_rect0); smk_kv("gap", p_miss);
    smk_kv("spin", p_spin); smk_kv("glow", p_glow);
    smk_puts("\r\n");

    if (id != 0x424c5432u) { smk_puts("[SMOKE] FAIL id\r\n"); ok = 0; }
    if (ec != 0u)          { smk_puts("[SMOKE] FAIL ec\r\n"); ok = 0; }
    if (p_corner != SMK_CLEAR) { smk_puts("[SMOKE] FAIL clear\r\n"); ok = 0; }
    if (p_rect0 != SMK_RECT0)  { smk_puts("[SMOKE] FAIL rect\r\n"); ok = 0; }
    if (p_miss != SMK_CLEAR)   { smk_puts("[SMOKE] FAIL gap\r\n"); ok = 0; }
    /* 旋转出来的 8x8 贴图：中心一定是白的（红只在贴图第 0 列，转不到中心） */
    if (p_spin != SMK_WHITE)   { smk_puts("[SMOKE] FAIL affine\r\n"); ok = 0; }
    /* 加算辉光：中心必须比底色亮 */
    if (p_glow == SMK_CLEAR)   { smk_puts("[SMOKE] FAIL add\r\n"); ok = 0; }
    smk_puts(ok ? "[SMOKE] PASS\r\n" : "[SMOKE] ----\r\n");
    return ok;
}
#endif

static void build_textures(void)
{
    uint8_t* p = blit2_hal_ddr_ptr(SMOKE_ASSET_BASE);
    int x, y;
    g_tex_white = SMOKE_ASSET_BASE;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            uint32_t c;
            if (x == 0) c = 0xFFFF3030u;             /* 左列红：一眼看出旋转方向 */
            else        c = 0xFFE0E0E0u;
            p[(y * 8 + x) * 4 + 0] = (uint8_t)(c);
            p[(y * 8 + x) * 4 + 1] = (uint8_t)(c >> 8);
            p[(y * 8 + x) * 4 + 2] = (uint8_t)(c >> 16);
            p[(y * 8 + x) * 4 + 3] = (uint8_t)(c >> 24);
        }
    g_tex_glow = SMOKE_ASSET_BASE + 8 * 8 * 4;
    p = blit2_hal_ddr_ptr(g_tex_glow);
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            int dx = x - 4, dy = y - 4;
            int d2 = dx * dx + dy * dy;              /* 0..32 */
            int a = 255 - d2 * 7;                    /* 中心 255 -> 边缘 ~31 */
            if (a < 0) a = 0;
            p[(y * 8 + x) * 4 + 0] = 0x60;           /* B */
            p[(y * 8 + x) * 4 + 1] = 0xC0;           /* G */
            p[(y * 8 + x) * 4 + 2] = 0xFF;           /* R */
            p[(y * 8 + x) * 4 + 3] = (uint8_t)a;
        }
}

/* 把 8x8 贴图摆到 (cx,cy)，中心对齐：z=0 原尺寸、z=1 放大 2 倍。
 * 逆变换矩阵 = R^T · (sw/bw)（s16.16），源原点对应包围盒左上角，
 * 于是包围盒中心正好采到贴图中心 —— 自检就靠这一点。
 * 只用 32 位运算：正变换 M = [[c,-s],[s,c]]<<z，逆变换 [[c,s],[-s,c]]>>(z+1)，
 * 一般矩阵求逆要 64 位除法 -> RV32IM 上会拉 __divdi3（-nostdlib 链接失败）。 */
static void sprite_rs(uint32_t tex, int cx, int cy, int32_t c, int32_t sn, int z,
                      int afop, int sw, int sh)
{
    int32_t s = 65536 >> (z + 1);                    /* sw/bw：包围盒每像素走多少源像素 */
    int32_t ia = (int32_t)(((int64_t)c * s) >> 16);
    int32_t ib = (int32_t)(((int64_t)sn * s) >> 16);
    int32_t ic = -ib, id = ia;
    int bw = sw << (z + 1), bh = sh << (z + 1);      /* 包围盒 */
    if (bw > FB_W) bw = FB_W;
    if (bh > FB_H) bh = FB_H;
    blit2_push_affine(tex,
                      FB0_BASE + (uint32_t)(cy - bh / 2) * FB_STRIDE
                                + (uint32_t)(cx - bw / 2) * 4u,
                      bw, bh, sw, sh, sw * 4, FB_STRIDE,
                      ia, ib, ic, id, 0, 0, afop, 255);
}

#ifdef SMOKE_PC_BUILD
#define smoke_entry smoke_app_main
#endif

int smoke_entry(int argc)
{
    int i;
    (void)argc;
#ifdef SMOKE_BOARD
    smk_step("a-entry");                         /* UART 通 = 打印到这里 */
#endif
    blit2_drv_init(SMOKE_DESC_BASE);
    build_textures();
#ifdef SMOKE_BOARD
    smk_step("b-init");                          /* APB 读得动 = 引擎寄存器可达 */
#endif

    blit2_frame_begin();
    blit2_clear(FB0_BASE, SMK_CLEAR);                         /* 1) 清屏 */

    for (i = 0; i < 8; i++)                                   /* 2) 一排实色块 */
        blit2_push_rect(BL2_SOLID, 0,
                        FB0_BASE + 300u * FB_STRIDE + (uint32_t)(40 + i * 70) * 4u,
                        60, 40, 0, FB_STRIDE,
                        0xFF000000u | (uint32_t)(0x20 + i * 28) << 16
                                     | (uint32_t)(0x80 - i * 8) << 8
                                     | (uint32_t)(0x40 + i * 20), 0, 255);

    /* 3) 8x8 贴图的六个姿态（0/45/90/135/180 度 + 2x 放大），证明旋转与缩放 */
    {
        /* s16.16 的 cos/sin：0/45/90/135/180/225 度 */
        static const int32_t cs[6] = { 65536, 46341, 0, -46341, -65536, -46341 };
        static const int32_t sn[6] = { 0, 46341, 65536, 46341, 0, -46341 };
        for (i = 0; i < 6; i++)
            sprite_rs(g_tex_white, 90 + i * 80, 180, cs[i], sn[i], (i == 5) ? 1 : 0,
                      AF_BLEND, 8, 8);
    }
    /* 4) ADD 叠三枚辉光（rRootage 的加算观感） */
    sprite_rs(g_tex_glow, 240, 340, 65536, 0, 1, AF_ADD, 8, 8);
    sprite_rs(g_tex_glow, 320, 340, 65536, 0, 2, AF_ADD, 8, 8);
    sprite_rs(g_tex_glow, 400, 340, 65536, 0, 1, AF_ADD, 8, 8);

    i = blit2_submit();                          /* 门铃：一批命令交给引擎 */
#ifdef SMOKE_BOARD
    smk_step("c-submit");                        /* 队列：等 done==count（200ms 超时） */
    if (i < 0) {                                 /* 队列不通就退回立即模式，定位是队列还是引擎 */
        int r = blit2_rect_now(BL2_SOLID, 0, FB0_BASE, 64, 64, 0, FB_STRIDE,
                               0xFFFF00FFu, 0, 255);
        smk_puts("\r\n[SMOKE] c2-now r="); smk_hex((uint32_t)r);
        smk_puts(" ec="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_ERRCODE));
        smk_puts(" done="); smk_hex(SMK_REG(BLIT2_APB_BASE + BL2_DESC_DONE));
    }
#endif
    if (i < 0) return 10 + (-i);                 /* 出错就返回非 0，便于串口看 */
    blit2_present(FB0_BASE);                     /* 交帧：scanout 开始扫 */

#ifdef SMOKE_BOARD
    smk_step("d-present");                       /* scanout 邮箱已收帧 */
    smoke_verify();                              /* 串口硬证据：寄存器 + DDR 回读 */
#endif

    /* 之后每帧重画：6 个精灵绕自己的中心转、3 枚辉光来回扫。
     * 每 60 帧打一次 fps（用 CLINT 计时）—— 上电就能看到引擎在实时出帧。 */
    {
        uint32_t f = 0, t0 = blit2_hal_tick(), t1;
        for (;;) {
            static const int32_t cs0[4] = { 65536, 0, -65536, 0 };
            static const int32_t sn0[4] = { 0, 65536, 0, -65536 };
            int32_t c = cs0[f & 3u], sn = sn0[f & 3u];
            int i2;
            blit2_frame_begin();
            blit2_push_rect(BL2_SOLID, 0, FB0_BASE, FB_W, FB_H, 0, FB_STRIDE, SMK_CLEAR, 0, 255);
            for (i2 = 0; i2 < 8; i2++)
                blit2_push_rect(BL2_SOLID, 0,
                                FB0_BASE + 300u * FB_STRIDE + (uint32_t)(40 + i2 * 70) * 4u,
                                60, 40, 0, FB_STRIDE,
                                0xFF000000u | (uint32_t)(0x20 + i2 * 28) << 16
                                             | (uint32_t)(0x80 - i2 * 8) << 8
                                             | (uint32_t)(0x40 + i2 * 20), 0, 255);
            for (i2 = 0; i2 < 6; i2++) {
                int32_t cr = (int32_t)(((int64_t)c * cs0[(f + i2) & 3u]
                                      - (int64_t)sn * sn0[(f + i2) & 3u]) >> 16);
                int32_t sr = (int32_t)(((int64_t)c * sn0[(f + i2) & 3u]
                                      + (int64_t)sn * cs0[(f + i2) & 3u]) >> 16);
                sprite_rs(g_tex_white, 90 + i2 * 80, 180, cr, sr, (i2 == 5) ? 1 : 0,
                          AF_BLEND, 8, 8);
            }
            {
                int gx = (int)((f * 3u) % 320u);
                sprite_rs(g_tex_glow, 160 + gx, 340, 65536, 0, 1, AF_ADD, 8, 8);
                sprite_rs(g_tex_glow, 480 - gx, 340, 65536, 0, 2, AF_ADD, 8, 8);
                sprite_rs(g_tex_glow, 320, 410, 65536, 0, 1, AF_ADD, 8, 8);
            }
            (void)blit2_submit();
            blit2_present(FB0_BASE);
            blit2_wait_vsync();                  /* 限到 ~60 fps，不白占 DDR 带宽 */
            f++;
            t1 = blit2_hal_tick();
            if (f % 60u == 0u) {
                uint32_t dt = (uint32_t)(t1 - t0);
                uint32_t us_frame = dt / 6000u;      /* CLINT 100 MHz：1 tick = 10 ns */
#ifdef SMOKE_BOARD
                smk_puts("\r\n[SMOKE] us/frame=");
                smk_hex(us_frame);
                smk_puts(" fps="); smk_hex(us_frame ? 1000000u / us_frame : 0u);
                smk_puts(" frames="); smk_hex(f);
                smk_puts(" err="); smk_hex(blit2_error());
#endif
                t0 = t1;
            }
        }
    }
    return 0;
}

#ifndef SMOKE_PC_BUILD
int main(int argc) { return smoke_entry(argc); }   /* 板端入口：start_app.S 的 call main */
#endif
