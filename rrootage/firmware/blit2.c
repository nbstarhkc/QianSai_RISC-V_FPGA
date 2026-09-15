/* blit2.c — 引擎驱动实现（双端编译，见 blit2.h 的说明）。
 *
 * 关键语义（照 RTL）：
 *   - 单发：写命令寄存器 -> control bit0 启动 -> 轮询 status.busy 落下
 *   - 队列：把 80 字节描述符写进 DDR（从 desc_base 起）-> 写 desc_count -> control bit2 门铃
 *           -> 引擎自己按 desc_base+idx*80 取指执行 -> desc_done 累加
 *   - present：等 scanout 的 pending 落下 -> 写 base -> 写 control bit0
 */
#include "blit2.h"

#define BL2_WR(o, v) blit2_hal_write(BLIT2_APB_BASE + (o), (uint32_t)(v))
#define BL2_RD(o)    blit2_hal_read(BLIT2_APB_BASE + (o))
#define SC_WR(o, v)  blit2_hal_write(SCANOUT_APB_BASE + (o), (uint32_t)(v))
#define SC_RD(o)     blit2_hal_read(SCANOUT_APB_BASE + (o))

static uint32_t g_desc_base;
static uint32_t g_count;
static uint32_t g_done0;      /* desc_done 基线：它是累计计数，门铃之间不复位 */

void blit2_drv_init(uint32_t desc_base)
{
    g_desc_base = desc_base;
    g_count = 0;
    g_done0 = 0;
    BL2_WR(BL2_DESC_BASE, desc_base);
    BL2_WR(BL2_DESC_COUNT, 0);
}

/* 等待上限（CLINT tick，100 MHz => 200 ms）：引擎一旦因为描述符非法停在半路，
 * 无超时的自旋会把整个 app 挂死（上板时的表现就是"串口一行都不输出"）。 */
#define BL2_TIMEOUT_TICKS 20000000u

void blit2_wait_idle(void)
{
    uint32_t t0 = blit2_hal_tick();
    while (BL2_RD(BL2_STATUS) & 1u) {            /* status.busy */
        if ((uint32_t)(blit2_hal_tick() - t0) > BL2_TIMEOUT_TICKS) return;
    }
}

uint32_t blit2_error(void) { return BL2_RD(BL2_ERRCODE); }
int blit2_pending(void) { return (int)(BL2_RD(BL2_DESC_DONE) < g_done0 + g_count); }

int blit2_rect_now(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
                   uint32_t color, uint32_t key, int alpha)
{
    blit2_wait_idle();
    BL2_WR(BL2_SRC, src);   BL2_WR(BL2_DST, dst);
    BL2_WR(BL2_W, (uint32_t)w); BL2_WR(BL2_H, (uint32_t)h);
    BL2_WR(BL2_SS, (uint32_t)ss); BL2_WR(BL2_DS, (uint32_t)ds);
    BL2_WR(BL2_COLOR, color); BL2_WR(BL2_R_KEY, key);
    BL2_WR(BL2_ALPHA, (uint32_t)(alpha & 0xff));
    BL2_WR(BL2_OP, (uint32_t)op);
    BL2_WR(BL2_CONTROL, 1u);                     /* bit0 start */
    blit2_wait_idle();
    return (int)BL2_RD(BL2_ERRCODE);
}

int blit2_affine_now(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh,
                     int ss, int ds, int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                     int32_t u0, int32_t v0, int afop, int alpha)
{
    blit2_wait_idle();
    BL2_WR(BL2_SRC, src);   BL2_WR(BL2_DST, dst);
    BL2_WR(BL2_W, (uint32_t)bw); BL2_WR(BL2_H, (uint32_t)bh);
    BL2_WR(BL2_SS, (uint32_t)ss); BL2_WR(BL2_DS, (uint32_t)ds);
    BL2_WR(BL2_M00, (uint32_t)m00); BL2_WR(BL2_M01, (uint32_t)m01);
    BL2_WR(BL2_M10, (uint32_t)m10); BL2_WR(BL2_M11, (uint32_t)m11);
    BL2_WR(BL2_U0, (uint32_t)u0);   BL2_WR(BL2_V0, (uint32_t)v0);
    BL2_WR(BL2_SW, (uint32_t)sw);   BL2_WR(BL2_SH, (uint32_t)sh);
    BL2_WR(BL2_AFOP, (uint32_t)afop); BL2_WR(BL2_ALPHA, (uint32_t)(alpha & 0xff));
    BL2_WR(BL2_OP, BL2_AFFINE);
    BL2_WR(BL2_CONTROL, 1u);
    blit2_wait_idle();
    return (int)BL2_RD(BL2_ERRCODE);
}

/* ---------------- 描述符队列 ---------------- */
void blit2_frame_begin(void)
{
    g_count = 0;
    BL2_WR(BL2_DESC_COUNT, 0);
}

static uint32_t* desc_slot(void)
{
    return (uint32_t*)blit2_hal_ddr_ptr(g_desc_base + g_count * BL2_DESC_BYTES);
}

int blit2_push_rect(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
                    uint32_t color, uint32_t key, int alpha)
{
    uint32_t* d = desc_slot();
    int i;
    if (g_count >= 4096u) return -1;
    for (i = 0; i < BL2_DESC_WORDS; i++) d[i] = 0;
    d[0] = (uint32_t)op; d[1] = src; d[2] = dst;
    d[3] = (uint32_t)w; d[4] = (uint32_t)h;
    d[5] = (uint32_t)ss; d[6] = (uint32_t)ds;
    d[7] = color; d[8] = key; d[9] = (uint32_t)(alpha & 0xff);
    g_count++;
    return (int)g_count;
}

int blit2_push_affine(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh,
                      int ss, int ds, int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                      int32_t u0, int32_t v0, int afop, int alpha)
{
    uint32_t* d = desc_slot();
    int i;
    if (g_count >= 4096u) return -1;
    for (i = 0; i < BL2_DESC_WORDS; i++) d[i] = 0;
    d[0] = BL2_AFFINE; d[1] = src; d[2] = dst;
    d[3] = (uint32_t)bw; d[4] = (uint32_t)bh;
    d[5] = (uint32_t)ss; d[6] = (uint32_t)ds;
    d[7] = 0; d[8] = 0; d[9] = (uint32_t)(alpha & 0xff);
    d[10] = (uint32_t)m00; d[11] = (uint32_t)m01;
    d[12] = (uint32_t)m10; d[13] = (uint32_t)m11;
    d[14] = (uint32_t)u0;  d[15] = (uint32_t)v0;
    d[16] = (uint32_t)sw;  d[17] = (uint32_t)sh;
    d[18] = (uint32_t)afop;
    g_count++;
    return (int)g_count;
}

int blit2_submit(void)
{
    uint32_t want = g_count;
    uint32_t t0, target;
    if (want == 0u) return 0;
    /* 门铃只在引擎空闲时被接受（RTL 的 `!busy` 条件），而且 desc_done 是累计计数、
     * 门铃之间不复位 —— 所以先等空闲、记下基线，再按"基线 + 本批条数"判断完成。
     * 少了这两条，第二帧起会立刻"完成"，门铃还会被丢，画面就停在上次的内容。 */
    blit2_wait_idle();
    g_done0 = BL2_RD(BL2_DESC_DONE);
    target = g_done0 + want;
    blit2_hal_barrier();                  /* 描述符必须先落到 DDR，再敲门铃 */
    BL2_WR(BL2_DESC_COUNT, want);         /* 门铃：引擎自己去取指执行 */
    BL2_WR(BL2_CONTROL, 4u);              /* bit2 queue_go */
    t0 = blit2_hal_tick();
    while (BL2_RD(BL2_DESC_DONE) < target) {
        if ((uint32_t)(blit2_hal_tick() - t0) > BL2_TIMEOUT_TICKS) return -2;   /* 超时 */
    }
    if (BL2_RD(BL2_ERRCODE) != 0u) return -3;
    return (int)want;
}

int blit2_clear(uint32_t fb_base, uint32_t argb)
{
    return blit2_push_rect(BL2_SOLID, 0, fb_base, FB_W, FB_H, 0, FB_STRIDE, argb, 0, 255);
}

int blit2_present(uint32_t fb_base)
{
    uint32_t t0 = blit2_hal_tick();
    /* scanout 的 mailbox 在上一帧 present 还没落地时会拒收，等它（ecs.c 同款做法） */
    while (SC_RD(SC_STATUS) & 2u) {
        if ((uint32_t)(blit2_hal_tick() - t0) > 5000000u) return -1;
    }
    SC_WR(SC_BASE, fb_base);
    if(SC_RD(SC_BASE)!=fb_base) return -2;
    blit2_hal_barrier();
    SC_WR(SC_CONTROL, 1u);
    return 0;
}

uint32_t blit2_frames(void) { return SC_RD(SC_FRAMES); }

/* 等 scanout 翻一帧（≈60 Hz）。引擎本身能跑几百 fps，不限速的话画面会太快、
 * 而且会白白占满 DDR 带宽。返回实际等待的微秒数（超时则返回超时值）。 */
uint32_t blit2_wait_vsync(void)
{
    uint32_t f0 = SC_RD(SC_FRAMES), t0 = blit2_hal_tick();
    while (SC_RD(SC_FRAMES) == f0) {
        /* 1 tick = 10 ns（100 MHz）-> 50 ms 要用 5,000,000。原来写的 50000 只有 0.5 ms，
         * 于是这个等待每次都立刻超时返回、present 落在显示帧中间（画面闪/撕裂）。 */
        if ((uint32_t)(blit2_hal_tick() - t0) > 5000000u) break;
    }
    return (uint32_t)(blit2_hal_tick() - t0);
}
