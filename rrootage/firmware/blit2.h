/* blit2.h — rrootage 板端引擎驱动（同一份源码双端编译：RV32IM 真板 / PC 接引擎模型）
 *
 * 寄存器与描述符布局逐条取自 rtl/blit_dma_v2.v 的文件头；scanout 的 present 协议
 * 取自 rtl/video_scanout.v + riscv_hdmi/firmware/ecs.c 的 present()。
 *
 * 双端编译靠 blit2_hal_*：板端是 MMIO 读写，PC 端接到 sim/blit2_sim.c 的模型上，
 * 于是"命令流/门铃/等完成"这段逻辑在烧板之前就能在 PC 上验证。
 */
#ifndef BLIT2_H
#define BLIT2_H

#include <stdint.h>

/* ---------------- 板端地址 ---------------- */
#define BLIT2_APB_BASE   0xf8100000u    /* IO_APB_SLAVE_0_INPUT + 0 */
#define SCANOUT_APB_BASE 0xf8100100u    /* + 0x100（ecs.c 的 V(o)） */

/* blit_dma_v2 寄存器（偏移） */
#define BL2_ID      0x00u
#define BL2_STATUS  0x04u
#define BL2_CONTROL 0x08u   /* bit0 start, bit1 clear, bit2 queue_go */
#define BL2_OP      0x0cu
#define BL2_SRC     0x10u
#define BL2_DST     0x14u
#define BL2_W       0x18u
#define BL2_H       0x1cu
#define BL2_SS      0x20u
#define BL2_DS      0x24u
#define BL2_COLOR   0x28u
#define BL2_CYCLES  0x2cu
#define BL2_PIXELS  0x30u
#define BL2_ERRCODE 0x34u
#define BL2_R_KEY   0x40u
#define BL2_ALPHA   0x44u
#define BL2_M00     0x48u
#define BL2_M01     0x4cu
#define BL2_M10     0x50u
#define BL2_M11     0x54u
#define BL2_U0      0x58u
#define BL2_V0      0x5cu
#define BL2_SW      0x60u
#define BL2_SH      0x64u
#define BL2_AFOP    0x68u
#define BL2_DESC_BASE  0x6cu
#define BL2_DESC_COUNT 0x70u
#define BL2_DESC_DONE  0x74u
#define BL2_DESC_IDX   0x78u
#define BL2_EXT_ID      0xa0u
#define BL2_EXT_CAPS    0xa4u
#define BL2_EXT_ENABLE  0xa8u
#define BL2_HW_REVISION 0xacu
#define BL2_OVERLAP     0xb0u
#define BL2_FEATURE_BG3    1u
#define BL2_FEATURE_SPARSE 2u
#define BL2_FEATURE_CACHE8 4u

/* 引擎 op（rect 语义，见 pixel_operator_v2 的映射） */
#define BL2_SOLID 1
#define BL2_COPY  2
#define BL2_OPKEY 3
#define BL2_BLEND 4
#define BL2_ADD   5
#define BL2_MOD   6
#define BL2_AFFINE 7
#define BL2_BG3    8
/* BG3 src points to three records below (96 bytes total). Descriptor key is
 * field_x, sw is field_width, color is clear ARGB; u0/v0 are at field_x,row0. */
typedef struct {
    int32_t m00, m01, m10, m11, u0, v0;
    uint32_t line_color, enabled;
} blit2_bg_plane;
/* affine 的 afop（直接是算子的编号） */
#define AF_BLEND 3
#define AF_ADD   4
#define AF_MOD   5

/* scanout 寄存器（偏移，相对 SCANOUT_APB_BASE） */
#define SC_ID       0x00u
#define SC_STATUS   0x04u   /* bit1 = pending */
#define SC_BASE     0x08u
#define SC_CONTROL  0x0cu   /* 写 bit0 -> present */
#define SC_FRAMES   0x14u
#define SC_FRONT    0x10u
#define SC_PRESENT_COUNT 0x24u
#define SC_SCAN_HASH 0x28u
#define SC_SCAN_BASE 0x2cu
#define SC_SCAN_SEQUENCE 0x30u
#define SC_EXT_ID   0x34u
#define SC_OWNERSHIP_ERRORS 0x38u

/* 帧缓冲（板端双缓冲；它们也在 v2 的 DMA 窗口 0x100000..0xFFFFFF 内） */
#define FB0_BASE 0x00100000u
#define FB1_BASE 0x00230000u
#define FB_W 640
#define FB_H 480
#define FB_STRIDE (FB_W * 4u)

/* 描述符（20 word / 80 字节）：[0]op [1]src [2]dst [3]w [4]h [5]ss [6]ds [7]color
 * [8]key [9]alpha [10]m00 [11]m01 [12]m10 [13]m11 [14]u0 [15]v0 [16]sw [17]sh
 * [18]afop [19]rsvd */
#define BL2_DESC_WORDS 20
#define BL2_DESC_BYTES 80

/* ---------------- 平台钩子（板端 = MMIO；PC = 引擎模型） ---------------- */
void     blit2_hal_write(uint32_t addr, uint32_t val);
uint32_t blit2_hal_read(uint32_t addr);
void     blit2_hal_barrier(void);
uint32_t blit2_hal_tick(void);                 /* 单调递增的微秒级计数（超时用） */
uint8_t* blit2_hal_ddr_ptr(uint32_t addr);     /* 建素材用：DDR 地址 -> 可写指针 */

/* ---------------- 驱动 API ---------------- */
void blit2_drv_init(uint32_t desc_base);   /* 驱动初始化（与引擎模型的 blit2_init 区分开） */          /* 写 desc_base、清 done/idx */
void blit2_wait_idle(void);                    /* 轮询 status.busy */

/* 立即模式（寄存器单发）：调试/零散命令用，每条约 11 拍 APB */
int blit2_rect_now(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
                   uint32_t color, uint32_t key, int alpha);
int blit2_affine_now(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh,
                     int ss, int ds, int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                     int32_t u0, int32_t v0, int afop, int alpha);

/* 描述符队列（一帧的量走这条：攒够 -> 一次门铃 -> 等完成） */
void blit2_frame_begin(void);
int  blit2_push_rect(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
                     uint32_t color, uint32_t key, int alpha);
int  blit2_push_affine(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh,
                       int ss, int ds, int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                       int32_t u0, int32_t v0, int afop, int alpha);
int  blit2_submit(void);                       /* 返回执行的命令条数，<0 = 引擎报错 */
int  blit2_pending(void);
uint32_t blit2_error(void);

/* 显示：把画好的缓冲交给 scanout（等上一帧 present 落地，最多 ~5 ms） */
int blit2_present(uint32_t fb_base); /* 0: queued; -1: timeout; -2: rejected */
uint32_t blit2_frames(void);        /* scanout 已扫过的帧数（只读） */
uint32_t blit2_wait_vsync(void);    /* 等 scanout 翻一帧，返回等待的微秒数 */

/* 便捷：整屏 SOLID 清屏（原版 glClear） */
int blit2_clear(uint32_t fb_base, uint32_t argb);

#endif /* BLIT2_H */
