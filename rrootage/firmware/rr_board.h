/* rr_board.h — 板端"板子环境"：真引擎 + 真 DDR + 预烘素材。
 *
 * 用法（关键）：板端编译时用 `-include firmware/rr_board.h`。本文件先占住
 * `BLIT2_SIM_H` 这个 guard，于是 sim/*.c 里的 `#include "blit2_sim.h"` 变成空操作
 * —— 游戏侧代码（draw2_sim.c / frame_sim.c / boss_sim.c …）一行不用改，
 * 拿到的却是真寄存器、真队列、真 DDR。
 *
 * 只有三类板端差异要显式处理（都在本工程的文件里，不碰 rRootage 的逻辑）：
 *   1. 文件读取（atlas.bin / *.bml）→ 换成预烘 blob 的原地解析（d2_init_mem /
 *      foe_load_barrage_mem）；
 *   2. 大对象（foes/g_runner/g_cmd）→ 放到 DDR 竞技场（.bss 放不下）；
 *   3. printf/snprintf → 串口（draw2 用它拼 cell 名、frame_sim 用它打每帧统计）。
 */
#ifndef RR_BOARD_H
#define RR_BOARD_H

#include <stdint.h>
#include <stddef.h>

/* ---------------- 板端 DDR 布局（与 sim/blit2_sim.h 同名同值） ---------------- */
#ifndef BLIT2_SIM_H
#define BLIT2_SIM_H
#define DDR_BASE    0x00100000u
#define FB0_BASE    0x00100000u
#define FB1_BASE    0x00230000u
#define FB_W        640
#define FB_H        480
#define FB_STRIDE   (FB_W * 4u)   /* 与 blit2.h 完全同形，避免重定义告警 */
#define FB_BYTES    (FB_STRIDE * FB_H)
#define DMA_LO      0x00100000u
#define DMA_HI      0x01000000u

typedef struct {
    uint32_t desc_base, desc_count, desc_done, desc_idx;
    uint64_t est_cycles;                 /* 板端 = 引擎真值（cycles 计数器） */
    uint32_t last_error;
} Blit2;
extern Blit2 blit2;

uint8_t* blit2_ddr(void);
void     blit2_init(void);
uint32_t blit2_alloc(uint32_t nbytes);
uint32_t blit2_fb(int which);
int      blit2_sc_pending(void);   /* scanout 是否还有未latch的 present */
void     blit2_desc_write(int idx, const uint32_t d[20]);
/* 双环 + 异步提交：blit2_ring_select(0/1) 选环 -> 写描述符 -> blit2_ring_submit() 敲门铃（不等）
 * -> blit2_ring_wait(target) 等某批画完。target 用 blit2_ring_expect() 的累计值。 */
void     blit2_ring_select(int ring);
void     blit2_ring_submit(void);
void     blit2_ring_wait(uint32_t target);
extern uint32_t blit2_slow_ms;   /* 最近一次 ring_wait 等到引擎画完的时长（ms） */
uint32_t blit2_ring_size(void);
uint32_t blit2_ring_done(void);
uint32_t blit2_ring_expect(void);
uint32_t blit2_ring_bg_params(void);
extern uint32_t blit2_ext_features;
int      blit2_queue_run(void);
void     blit2_stats_reset(void);
int      blit2_selftest(void);
/* engine op（rect 语义）与 affine 的 afop —— 与 sim/blit2_sim.h 同值 */
enum { BL2_SOLID = 1, BL2_COPY = 2, BL2_KEY = 3, BL2_ALPHA = 4, BL2_ADD = 5,
       BL2_MOD = 6, BL2_AFFINE = 7, BL2_BG3 = 8 };
enum { AF_BLEND = 3, AF_ADD = 4, AF_MOD = 5, AF_MAX = 6 };
#endif /* BLIT2_SIM_H */

/* ---------------- 板端专用地址 ---------------- */
#define RR_DESC_BASE   0x00360000u   /* 描述符环（4096×80B） */
#define RR_ATLAS_BASE  0x00700000u   /* 图集 cell 落点 */
#define RR_ALLOC_BASE  0x007C0000u   /* 运行时烘焙 cell（线/三角/碎片）bump 起点 */
#define RR_ARENA_BASE  0x00800000u   /* 大对象竞技场（foes / runner / cmd） */

/* CLINT mtime：100 MHz，1 tick = 10 ns（blit2_hal_rv.c） */
uint32_t blit2_hal_tick(void);
int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */
void rr_log_poll(void);
void rr_log_set_async(int enable);
extern unsigned rr_log_dropped;
uint32_t rr_keys(void);          /* 板载 4 键：bit0..3 = KEY1..4（1=按下） */
#ifdef RR_USB_HW
int rr_gamepad_poll(int *dx, int *dy);
void rr_gamepad_stats(void);
#endif
void rr_uart_write(const uint8_t* p, uint32_t n);   /* 原样写字节流（截图） */

/* 大对象指针：板端定义在 rr_board.c（指向竞技场），PC 端是普通数组 */
void* rr_arena_alloc(uint32_t bytes, uint32_t align);

/* ---------------- 板端资源 ---------------- */
int  rr_assets_load(void);            /* 图集 blob → DDR + 弹幕原地解析 */
int  rr_barrage_count(void);

/* ---------------- 板端入口 ---------------- */
int  rr_game_main(void);

/* 板端诊断 trace（PC 上是空操作） */
#ifdef RR_BOARD
int rr_printf(const char* fmt, ...);
#define RR_TRACE(...) rr_printf(__VA_ARGS__)
#else
#define RR_TRACE(...) ((void)0)
#endif

/* printf/snprintf（串口） */
/* 板端驱动（blit2.c）里游戏循环要用的几个 */
void blit2_wait_idle(void);
int blit2_present(uint32_t fb_base);
uint32_t blit2_wait_vsync(void);
void d2_init_mem(const void* cells, int n, uint32_t ddr_base);

int  rr_printf(const char* fmt, ...);
int  rr_snprintf(char* buf, size_t n, const char* fmt, ...);

#endif /* RR_BOARD_H */
