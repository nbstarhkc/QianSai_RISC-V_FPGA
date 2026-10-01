/* blit2_sim.h — PC 端「板子环境」：blit_dma_v2 + pixel_operator_v2 的功能模型。
 *
 * 目的：让 rRootage 的渲染真正走我们的引擎（而不是 Python numpy 合成），
 * 从而在没有板子的情况下验证命令流/描述符/带宽预算。
 *
 * 忠实度依据（逐条对齐 RTL，不是"照着文档猜"）：
 *   - pixel_operator_v2.v 的 div255/mix/mix_add/mix_mod（含 16 位上下文回绕）
 *   - pixel_operator_v2.v 的写选通：SOLID/COPY 恒写；KEY 判 src!=key；
 *     ALPHA 判 src.a!=0 && ga!=0；ADD 判 a!=0；MOD 判 src.a!=0
 *   - blit_dma_v2.v 的 op 映射：rect op1..6 -> operator 0..5；affine 直接用 cfg_afop(3..5)
 *   - blit_dma_v2.v 的 affine 整数步进（与 tests/tb_blit_dma_v2.sv 的 aff_check 同式）：
 *       u_s = u0 + m00*x + m01*y ; v_s = v0 + m10*x + m11*y ; uu = u_s>>>16 ; vv = v_s>>>16
 *       越界像素喂 alpha=0（由算子的 alpha 门自己丢弃）
 *   - 参数校验条件（*_ok）与 RTL 一致
 *   - DDR 布局取自板端：FB0=0x00100000 / FB1=0x00230000，640x480 ARGB8888，
 *     stride=640*4；DMA 窗口 0x00100000..0x00FFFFFF
 */
#ifndef BLIT2_SIM_H
#define BLIT2_SIM_H

#include <stdint.h>

/* ---------------- 板端 DDR 布局 ---------------- */
#define DDR_BASE    0x00100000u
#define DDR_SIZE    (16u << 20)
#define FB0_BASE    0x00100000u
#define FB1_BASE    0x00230000u
#define FB_W        640
#define FB_H        480
#define FB_STRIDE   (FB_W * 4)
#define FB_BYTES    (FB_STRIDE * FB_H)

/* DMA 地址窗口（RTL: 0x00100000..0x00FFFFFF） */
#define DMA_LO      0x00100000u
#define DMA_HI      0x01000000u

/* ---------------- 寄存器映射（与 RTL 注释一字对应） ---------------- */
enum {
    BL2_ID = 0x00, BL2_STATUS = 0x04, BL2_CONTROL = 0x08, BL2_OP = 0x0c,
    BL2_SRC = 0x10, BL2_DST = 0x14, BL2_W = 0x18, BL2_H = 0x1c,
    BL2_SS = 0x20, BL2_DS = 0x24, BL2_COLOR = 0x28, BL2_CYCLES = 0x2c,
    BL2_PIXELS = 0x30, BL2_ERRCODE = 0x34, BL2_SEQ = 0x38, BL2_SCRATCH = 0x3c,
    BL2_R_KEY = 0x40, BL2_R_ALPHA = 0x44,
    BL2_M00 = 0x48, BL2_M01 = 0x4c, BL2_M10 = 0x50, BL2_M11 = 0x54,
    BL2_U0 = 0x58, BL2_V0 = 0x5c, BL2_SW = 0x60, BL2_SH = 0x64, BL2_AFOP = 0x68,
    BL2_DESC_BASE = 0x6c, BL2_DESC_COUNT = 0x70, BL2_DESC_DONE = 0x74, BL2_DESC_IDX = 0x78,
    BL2_FLAGS = 0x7c
};

/* engine op（rect 语义） */
enum { BL2_SOLID = 1, BL2_COPY = 2, BL2_KEY = 3, BL2_ALPHA = 4, BL2_ADD = 5, BL2_MOD = 6, BL2_AFFINE = 7 };
/* affine 的 afop（直接进算子的编号：3=blend 4=add 5=mod） */
enum { AF_BLEND = 3, AF_ADD = 4, AF_MOD = 5, AF_MAX = 6 };

/* 错误码（RTL 的 error_code 语义，够用即可） */
enum { E_OK = 0, E_DIMS = 1, E_AFF_DIMS = 2, E_SRC_RANGE = 3, E_DST_RANGE = 4,
       E_STRIDE = 5, E_OVERLAP = 6, E_OP = 7 };

typedef struct {
    /* 寄存器堆 */
    uint32_t op, src, dst, w, h, ss, ds, color, key, alpha;
    uint32_t m00, m01, m10, m11, u0, v0, sw, sh, afop, flags;
    uint32_t desc_base, desc_count, desc_done, desc_idx;
    /* 统计（一帧清一次） */
    uint64_t px_rect, px_affine, px_written, px_read, px_dropped;
    uint64_t desc_exec, est_cycles;
    uint64_t ops_used[8];
    uint32_t last_error;
} Blit2;

extern Blit2 blit2;

uint8_t* blit2_ddr(void);
void     blit2_init(void);
uint32_t blit2_alloc(uint32_t nbytes);        /* bump 分配器（构建期往 DDR 放素材） */
uint32_t blit2_fb(int which);                 /* 0 -> FB0, 1 -> FB1 */

void     blit2_reg_write(uint16_t addr, uint32_t val);
uint32_t blit2_reg_read(uint16_t addr);
int      blit2_exec(void);                    /* 执行寄存器里的命令 -> 错误码 */
int      blit2_queue_run(void);               /* 描述符队列：执行 desc_count 条 -> 条数/-1 */
void     blit2_stats_reset(void);
void     blit2_stats_report(const char* tag);

/* 便捷发射（游戏渲染层用） */
int blit2_rect(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
               uint32_t color, uint32_t key, int alpha);
int blit2_affine(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh, int ss, int ds,
                 int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                 int32_t u0, int32_t v0, int afop, int alpha);
/* 带 flags（bit0=wrap 平铺，bit1=源不透明不读 dst）的 affine */
int blit2_affine_f(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh, int ss, int ds,
                   int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                   int32_t u0, int32_t v0, int afop, int alpha, uint32_t flags);

/* 自检：把 tests/tb_blit_dma_v2.sv 的 T4/T5/T6/T7 在模型上重跑，返回错误数 */
int blit2_selftest(void);

/* 把像素写进描述符队列（构建期或每帧用） */
void blit2_desc_write(int idx, const uint32_t d[20]);

#endif /* BLIT2_SIM_H */
