/* queue_probe.c — 上板阶梯探针：找出"引擎跑完之后 CPU 不能写 DDR"的触发条件
 *
 * 判决树（每一步之后都测一次 DDR 读 + DDR 写）：
 *   基线（引擎没跑过） -> 立即模式 rect -> 队列 rect -> 队列 affine(blend) -> 队列 affine(add)
 * 每次测试先打 tag-rd（读），再打 tag-wr（写），谁没打出来就是谁挂。
 * 板端无调试器，这是唯一能拿到"哪条通路挂"的办法。
 */
#include "blit2.h"

#ifndef SMOKE_DESC_BASE
#define SMOKE_DESC_BASE 0x00360000u     /* 与 smoke_main.c 同一描述符环 */
#endif

#ifdef SMOKE_BOARD
#include "soc.h"
#define QP_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
static void qp_putc(char c)
{
    while (((QP_REG(SYSTEM_UART_0_IO_CTRL + 4u) >> 16) & 0xffu) == 0u) { }
    QP_REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)(uint8_t)c;
}
static void qp_puts(const char *s) { while (*s) qp_putc(*s++); }
static void qp_hex(uint32_t v)
{
    int n;
    for (n = 28; n >= 0; n -= 4) qp_putc("0123456789abcdef"[(v >> n) & 15u]);
}
#define BL2_WR(o, v) blit2_hal_write(BLIT2_APB_BASE + (o), (uint32_t)(v))
#define BL2_RD(o)    blit2_hal_read(BLIT2_APB_BASE + (o))

#define QP_FB  0x00100000u
#define QP_STRIDE (640u * 4u)

static void qp_line(const char *tag)
{
    qp_puts("\r\n[QP] "); qp_puts(tag);
    qp_puts(" st="); qp_hex(BL2_RD(BL2_STATUS));
    qp_puts(" dd="); qp_hex(BL2_RD(BL2_DESC_DONE));
    qp_puts(" idx="); qp_hex(BL2_RD(BL2_DESC_IDX));
    qp_puts(" cy="); qp_hex(BL2_RD(BL2_CYCLES));
    qp_puts(" px="); qp_hex(BL2_RD(BL2_PIXELS));
    qp_puts(" ec="); qp_hex(BL2_RD(BL2_ERRCODE));
}

/* DDR 读 + 写各打一次点：读成功但写挂 => 写通路被卡死 */
static void qp_ddr(const char *tag)
{
    volatile uint32_t *p = (volatile uint32_t *)0x003C0800u;
    uint32_t v;
    qp_puts("\r\n[QP] "); qp_puts(tag);
    qp_puts("-rd"); v = *p;
    qp_puts("-v="); qp_hex(v);
    *p = 0xA5A5A5A5u + v;
    qp_puts("-wr-ok-rb="); qp_hex(*p);
}

static void qp_spin(uint32_t usec)
{
    uint32_t t0 = blit2_hal_tick();
    while ((uint32_t)(blit2_hal_tick() - t0) < usec) { }
}

/* 门铃 + 等完（上限 100 ms），完成后打一行寄存器 */
static void qp_queue(const char *tag, uint32_t n)
{
    uint32_t t0, i, dd0, target;
    dd0 = BL2_RD(BL2_DESC_DONE);
    target = dd0 + n;
    blit2_hal_barrier();
    BL2_WR(BL2_DESC_COUNT, n);
    BL2_WR(BL2_CONTROL, 4u);
    t0 = blit2_hal_tick();
    for (i = 0; i < 120; i++) {
        if (BL2_RD(BL2_DESC_DONE) >= target) break;
        if ((BL2_RD(BL2_STATUS) & 1u) == 0u && i > 1) break;
        qp_spin(1000);
    }
    qp_line(tag);   /* 行末带 cy/px，能看出这一批跑没跑完 */
}

int probe_main(int argc)
{
    (void)argc;
    blit2_drv_init(SMOKE_DESC_BASE);

    qp_puts("\r\n[QP] start");
    qp_line("idle");
    qp_ddr("t0-base");

    /* 1) 立即模式 rect */
    (void)blit2_rect_now(BL2_SOLID, 0, QP_FB, 16, 16, 0, QP_STRIDE, 0xFF00FF00u, 0, 255);
    qp_line("imm");
    qp_ddr("t1-imm");

    /* 2) 队列：1 条 rect */
    blit2_frame_begin();
    blit2_push_rect(BL2_SOLID, 0, QP_FB + 64u * 4u, 16, 16, 0, QP_STRIDE,
                    0xFF0000FFu, 0, 255);
    qp_queue("q-rect", 1);
    qp_ddr("t2-rect");

    /* 3) 队列：1 条 affine（blend，读 dst） */
    blit2_frame_begin();
    blit2_push_affine(QP_FB + QP_STRIDE * 128u, QP_FB + QP_STRIDE * 160u,
                      16, 16, 16, 16, QP_STRIDE, QP_STRIDE,
                      65536, 0, 0, 65536, 0, 0, AF_BLEND, 255);
    qp_queue("q-aff-blend", 1);
    qp_ddr("t3-aff-blend");

    /* 4) 队列：1 条 affine（add） */
    blit2_frame_begin();
    blit2_push_affine(QP_FB + QP_STRIDE * 192u, QP_FB + QP_STRIDE * 224u,
                      16, 16, 16, 16, QP_STRIDE, QP_STRIDE,
                      65536, 0, 0, 65536, 0, 0, AF_ADD, 255);
    qp_queue("q-aff-add", 1);
    qp_ddr("t4-aff-add");

    /* 5) 队列：1 条大 rect（清屏量级，看是不是"跑得久"本身触发的） */
    blit2_frame_begin();
    blit2_push_rect(BL2_SOLID, 0, QP_FB, 640, 480, 0, QP_STRIDE, 0xFF0D0F12u, 0, 255);
    qp_queue("q-big", 1);
    qp_ddr("t5-big");

    qp_puts("\r\n[QP] done\r\n");
    for (;;) { }
    return 0;
}

/* 板上入口：start_app.S 的 call main */
int main(int argc) { return probe_main(argc); }
#endif /* SMOKE_BOARD */
