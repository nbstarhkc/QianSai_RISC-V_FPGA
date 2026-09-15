/* blit2_sim.c — 引擎功能模型（见 blit2_sim.h 的忠实度说明）。 */
#include "blit2_sim.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

Blit2 blit2;
static uint8_t g_ddr[DDR_SIZE];
static uint32_t g_bump;          /* bump 分配器游标（DDR 偏移） */

uint8_t* blit2_ddr(void) { return g_ddr; }
uint32_t blit2_fb(int which) { return which ? FB1_BASE : FB0_BASE; }

void blit2_init(void)
{
    memset(&blit2, 0, sizeof(blit2));
    memset(g_ddr, 0, sizeof(g_ddr));
    /* 布局（板端）：0x00100000 FB0、0x00230000 FB1，各 640*480*4 = 0x12C000 字节。
     * 素材/描述符必须放在这两个 framebuffer 之后 —— 否则 atlas 会落在 FB 里，
     * 渲染时 dst 写进素材、src 读进画面，两边都错。 */
    g_bump = (FB1_BASE - DDR_BASE) + FB_BYTES;      /* = 0x35C000 */
    g_bump = (g_bump + 0xFFFFu) & ~0xFFFFu;         /* 对齐到 64 KiB -> 0x360000 */
    blit2.op = 0;
}

uint32_t blit2_alloc(uint32_t nbytes)
{
    uint32_t a = (g_bump + 3u) & ~3u;
    if (a + nbytes > DDR_SIZE) {
        fprintf(stderr, "[blit2] DDR exhausted (%u + %u)\n", a, nbytes);
        exit(1);
    }
    g_bump = a + nbytes;
    return DDR_BASE + a;
}

static inline uint8_t* p8(uint32_t addr)
{
    uint32_t off = addr - DDR_BASE;
    if (off >= DDR_SIZE) { fprintf(stderr, "[blit2] DDR access out of range: %08x\n", addr); exit(1); }
    return &g_ddr[off];
}
static inline uint32_t rd32(uint32_t addr) { uint32_t v; memcpy(&v, p8(addr), 4); return v; }
static inline void wr32(uint32_t addr, uint32_t v) { memcpy(p8(addr), &v, 4); }

/* ---------------- pixel_operator_v2 的算术（逐位对齐） ---------------- */
static inline uint8_t po_div255(uint32_t n)          /* n 已被 16 位上下文回绕 */
{
    uint32_t t = (n + (n >> 8) + 1u) & 0xFFFFu;      /* RTL: t = n + {8'b0,n[15:8]} + 1 (16-bit) */
    return (uint8_t)(t >> 8);
}
static inline uint8_t po_mix(uint8_t sv, uint8_t dv, uint8_t a, uint8_t ia)
{
    uint32_t n = ((uint32_t)sv * a + (uint32_t)dv * ia + 127u) & 0xFFFFu;
    return po_div255(n);
}
static inline uint8_t po_mix_add(uint8_t sv, uint8_t dv, uint8_t a)
{
    uint32_t t = ((uint32_t)sv * a + 127u) & 0xFFFFu;
    uint32_t sum = (uint32_t)po_div255(t) + dv;
    return sum > 255u ? 0xFFu : (uint8_t)sum;
}
static inline uint8_t po_mix_max(uint8_t sv, uint8_t dv, uint8_t a)
{
    uint32_t t = ((uint32_t)sv * a + 127u) & 0xFFFFu;
    uint8_t c = po_div255(t);
    return c > dv ? c : dv;
}
static inline uint8_t po_mix_mod(uint8_t sv, uint8_t dv)
{
    uint32_t n = ((uint32_t)sv * dv + 127u) & 0xFFFFu;
    return po_div255(n);
}

/* 算子：返回像素 + 写选通（与 pixel_operator_v2.v 的 case 一一对应） */
static uint32_t po_apply(int op, uint32_t src, uint32_t dst, uint32_t solid,
                         uint32_t key, uint8_t ga, int* wr)
{
    uint8_t sa = (uint8_t)(src >> 24);
    uint8_t a  = po_div255(((uint32_t)sa * ga + 127u) & 0xFFFFu);
    uint8_t ia = (uint8_t)(255u - a);
    switch (op) {
    case 0: *wr = 1; return solid;
    case 1: *wr = 1; return src;
    case 2: *wr = (src != key); return src;
    case 3: *wr = (sa != 0 && ga != 0);
            return 0xFF000000u
                 | ((uint32_t)po_mix((uint8_t)(src >> 16), (uint8_t)(dst >> 16), a, ia) << 16)
                 | ((uint32_t)po_mix((uint8_t)(src >> 8),  (uint8_t)(dst >> 8),  a, ia) << 8)
                 |  (uint32_t)po_mix((uint8_t)src,         (uint8_t)dst,         a, ia);
    case 4: *wr = (a != 0);
            return 0xFF000000u
                 | ((uint32_t)po_mix_add((uint8_t)(src >> 16), (uint8_t)(dst >> 16), a) << 16)
                 | ((uint32_t)po_mix_add((uint8_t)(src >> 8),  (uint8_t)(dst >> 8),  a) << 8)
                 |  (uint32_t)po_mix_add((uint8_t)src,         (uint8_t)dst,         a);
    case 6: *wr = (a != 0);
            return 0xFF000000u
                 | ((uint32_t)po_mix_max((uint8_t)(src >> 16), (uint8_t)(dst >> 16), a) << 16)
                 | ((uint32_t)po_mix_max((uint8_t)(src >> 8),  (uint8_t)(dst >> 8),  a) << 8)
                 |  (uint32_t)po_mix_max((uint8_t)src,         (uint8_t)dst,         a);
    case 5: *wr = (sa != 0);
            return 0xFF000000u
                 | ((uint32_t)po_mix_mod((uint8_t)(src >> 16), (uint8_t)(dst >> 16)) << 16)
                 | ((uint32_t)po_mix_mod((uint8_t)(src >> 8),  (uint8_t)(dst >> 8))  << 8)
                 |  (uint32_t)po_mix_mod((uint8_t)src,         (uint8_t)dst);
    default: *wr = 0; return 0;
    }
}

/* ---------------- 参数校验（照抄 RTL 的 *_ok / source_end 公式） ----------------
 * RTL:  source_rows = (rows-1)*ss ; source_end = src + source_rows + w*4
 *       dest_rows   = (h-1)*ds    ; dest_end   = dst + dest_rows   + w*4
 * affine: source_end = src + (sh-1)*ss + sw*4（ACHK），且只判上界（下界由 dims_aff_ok 管）
 */
static int check_rect(uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                      uint32_t ss, uint32_t ds, int src_read, int dst_read)
{
    uint64_t src_end = (uint64_t)src + (uint64_t)(h - 1) * ss + (uint64_t)w * 4;
    uint64_t dst_end = (uint64_t)dst + (uint64_t)(h - 1) * ds + (uint64_t)w * 4;
    if (!(w > 0 && w <= 2048 && h > 0 && h <= 2048)) return E_DIMS;
    if (!(dst >= DMA_LO && dst_end <= DMA_HI && (dst & 3) == 0 && (ds & 3) == 0
          && ds >= w * 4 && ds <= 65532)) return E_DST_RANGE;
    if (src_read && !(src >= DMA_LO && src_end <= DMA_HI && (src & 3) == 0 && (ss & 3) == 0
                      && ss >= w * 4 && ss <= 65532)) return E_SRC_RANGE;
    if (src_read && dst_read &&
        ((uint64_t)src < dst_end) && ((uint64_t)dst < src_end)) return E_OVERLAP;
    return E_OK;
}

int blit2_exec(void)
{
    uint32_t op = blit2.op;
    int err = E_OK;
    int w = (int)blit2.w, h = (int)blit2.h;

    if (op < BL2_SOLID || op > BL2_AFFINE) { blit2.last_error = E_OP; return E_OP; }

    if (op == BL2_AFFINE) {
        /* 与 RTL 的 dims_aff_ok 同条件（含 flags：bit0 wrap 要求 sw/sh 为 2 的幂） */
        int aff_wrap = (blit2.flags & 1u) != 0;
        int aff_opq  = (blit2.flags & 2u) != 0;
        int swp2 = blit2.sw && ((blit2.sw & (blit2.sw - 1u)) == 0);
        int shp2 = blit2.sh && ((blit2.sh & (blit2.sh - 1u)) == 0);
        if (!(blit2.sw > 0 && blit2.sw <= 64 && blit2.sh > 0 && blit2.sh <= 64
              && blit2.sw * blit2.sh <= 4096 && blit2.afop >= 3 && blit2.afop <= 6
              && blit2.src >= DMA_LO && (blit2.src & 3) == 0
              && (blit2.ss & 3) == 0 && blit2.ss >= blit2.sw * 4 && blit2.ss <= 65532
              && (!aff_wrap || (swp2 && shp2)))) {
            fprintf(stderr, "[blit2] AFF_DIMS: src=%08x dst=%08x w=%u h=%u ss=%u ds=%u sw=%u sh=%u afop=%u flags=%u\n",
                    blit2.src, blit2.dst, blit2.w, blit2.h, blit2.ss, blit2.ds,
                    blit2.sw, blit2.sh, blit2.afop, blit2.flags);
            blit2.last_error = E_AFF_DIMS; return E_AFF_DIMS;
        }
        {   /* affine：dst 按 rect 规则；src 只判上界（RTL ACHK2） */
            uint64_t d_end = (uint64_t)blit2.dst + (uint64_t)(blit2.h - 1) * blit2.ds
                           + (uint64_t)blit2.w * 4;
            uint64_t s_end = (uint64_t)blit2.src + (uint64_t)(blit2.sh - 1) * blit2.ss
                           + (uint64_t)blit2.sw * 4;
            if (!(blit2.w > 0 && blit2.w <= 2048 && blit2.h > 0 && blit2.h <= 2048)) return blit2.last_error = E_DIMS;
            if (!(blit2.dst >= DMA_LO && d_end <= DMA_HI && (blit2.dst & 3) == 0
                  && (blit2.ds & 3) == 0 && blit2.ds >= blit2.w * 4 && blit2.ds <= 65532))
                return blit2.last_error = E_DST_RANGE;
            if (s_end > DMA_HI) return blit2.last_error = E_SRC_RANGE;
        }

        /* 1) 源矩形入 stage（逐行按 ss 取，行内 dw 字节） */
        uint32_t st[64 * 64];
        int sx, sy;
        for (sy = 0; sy < (int)blit2.sh; sy++)
            for (sx = 0; sx < (int)blit2.sw; sx++)
                st[sy * blit2.sw + sx] = rd32(blit2.src + (uint32_t)sy * blit2.ss + (uint32_t)sx * 4);
        blit2.px_read += (uint64_t)blit2.sw * blit2.sh;

        /* 2) 目标包围盒逐像素：u_s = u0+m00*x+m01*y（int32 环绕，与 RTL 一致） */
        int x, y;
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) {
                int32_t us = (int32_t)blit2.u0 + (int32_t)blit2.m00 * x + (int32_t)blit2.m01 * y;
                int32_t vs = (int32_t)blit2.v0 + (int32_t)blit2.m10 * x + (int32_t)blit2.m11 * y;
                int uu = us >> 16, vv = vs >> 16;
                uint32_t sp = 0, dp = 0;
                uint32_t daddr = blit2.dst + (uint32_t)y * blit2.ds + (uint32_t)x * 4;
                int wr;
                blit2.px_affine++;
                if (aff_wrap) {
                    /* 平铺：坐标按 2 的幂取模（与 RTL 的掩码一致，负数也正确） */
                    sp = st[((unsigned)vv & ((unsigned)blit2.sh - 1u)) * blit2.sw
                          + ((unsigned)uu & ((unsigned)blit2.sw - 1u))];
                } else if (uu >= 0 && uu < (int)blit2.sw && vv >= 0 && vv < (int)blit2.sh) {
                    sp = st[vv * blit2.sw + uu];
                } else {
                    blit2.px_dropped++;              /* 越界 -> src=0 -> alpha 门丢弃 */
                }
                if (!aff_opq) { dp = rd32(daddr); blit2.px_read++; }
                {
                    /* flags bit1 -> KEY（算子 2）：src==key 的 texel 不写 */
                    uint32_t outp = po_apply(aff_opq ? 2 : (int)blit2.afop, sp, dp, 0,
                                             blit2.key, (uint8_t)blit2.alpha, &wr);
                    if (wr) { wr32(daddr, outp); blit2.px_written++; }
                }
            }
        }
        blit2.ops_used[(aff_opq ? 2 : (int)blit2.afop) & 7]++;
        blit2.est_cycles += 64 + (uint64_t)blit2.sw * blit2.sh + (uint64_t)w * h
                          + (uint64_t)((h + 31) / 32) * (aff_opq ? 8 : 16);
        return E_OK;
    }

    /* rect: op1..6 -> operator op-1 */
    {
        int src_read = (op >= BL2_COPY);         /* RTL: src_read_op = op in 2..6 */
        int dst_read = (op >= BL2_ALPHA);        /* RTL: dst_read_op = op in 4..6 */
        err = check_rect(blit2.src, blit2.dst, blit2.w, blit2.h, blit2.ss, blit2.ds, src_read, dst_read);
        if (err) { blit2.last_error = err; return err; }
        int x, y;
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) {
                uint32_t saddr = blit2.src + (uint32_t)y * blit2.ss + (uint32_t)x * 4;
                uint32_t daddr = blit2.dst + (uint32_t)y * blit2.ds + (uint32_t)x * 4;
                uint32_t sp = src_read ? rd32(saddr) : 0;
                uint32_t dp = dst_read ? rd32(daddr) : 0;
                int wr;
                uint32_t outp;
                blit2.px_rect++;
                if (src_read) blit2.px_read++;
                if (dst_read) blit2.px_read++;
                outp = po_apply((int)op - 1, sp, dp, blit2.color, blit2.key,
                                (uint8_t)blit2.alpha, &wr);
                if (wr) { wr32(daddr, outp); blit2.px_written++; }
            }
        }
        blit2.ops_used[op & 7]++;
        blit2.est_cycles += 32 + (uint64_t)w * h + (uint64_t)h * 6;
    }
    return E_OK;
}

/* ---------------- 寄存器 ---------------- */
void blit2_reg_write(uint16_t addr, uint32_t val)
{
    switch (addr) {
    case BL2_OP: blit2.op = val; break;
    case BL2_SRC: blit2.src = val; break;
    case BL2_DST: blit2.dst = val; break;
    case BL2_W: blit2.w = val; break;
    case BL2_H: blit2.h = val; break;
    case BL2_SS: blit2.ss = val; break;
    case BL2_DS: blit2.ds = val; break;
    case BL2_COLOR: blit2.color = val; break;
    case BL2_R_KEY: blit2.key = val; break;
    case BL2_R_ALPHA: blit2.alpha = val & 0xff; break;
    case BL2_M00: blit2.m00 = val; break;
    case BL2_M01: blit2.m01 = val; break;
    case BL2_M10: blit2.m10 = val; break;
    case BL2_M11: blit2.m11 = val; break;
    case BL2_U0: blit2.u0 = val; break;
    case BL2_V0: blit2.v0 = val; break;
    case BL2_SW: blit2.sw = val; break;
    case BL2_SH: blit2.sh = val; break;
    case BL2_AFOP: blit2.afop = val; break;
    case BL2_FLAGS: blit2.flags = val; break;
    case BL2_DESC_BASE: blit2.desc_base = val; break;
    case BL2_DESC_COUNT: blit2.desc_count = val; break;
    default: break;
    }
}

uint32_t blit2_reg_read(uint16_t addr)
{
    switch (addr) {
    case BL2_DESC_DONE: return blit2.desc_done;
    case BL2_DESC_IDX: return blit2.desc_idx;
    case BL2_ERRCODE: return blit2.last_error;
    case BL2_FLAGS: return blit2.flags;
    case BL2_CYCLES: return (uint32_t)blit2.est_cycles;
    case BL2_PIXELS: return (uint32_t)(blit2.px_rect + blit2.px_affine);
    default: return 0;
    }
}

/* ---------------- 描述符队列 ---------------- */
void blit2_desc_write(int idx, const uint32_t d[20])
{
    memcpy(p8(blit2.desc_base + (uint32_t)idx * 80u), d, 80);
}

int blit2_queue_run(void)
{
    int n = 0;
    for (blit2.desc_idx = 0; blit2.desc_idx < blit2.desc_count; blit2.desc_idx++) {
        uint32_t d[20];
        int err;
        memcpy(d, p8(blit2.desc_base + blit2.desc_idx * 80u), 80);
        blit2.op = d[0]; blit2.src = d[1]; blit2.dst = d[2];
        blit2.w = d[3]; blit2.h = d[4]; blit2.ss = d[5]; blit2.ds = d[6];
        blit2.color = d[7]; blit2.key = d[8]; blit2.alpha = d[9] & 0xff;
        blit2.m00 = d[10]; blit2.m01 = d[11]; blit2.m10 = d[12]; blit2.m11 = d[13];
        blit2.u0 = d[14]; blit2.v0 = d[15];
        blit2.sw = d[16]; blit2.sh = d[17]; blit2.afop = d[18] & 7;
        blit2.flags = d[19];
        err = blit2_exec();
        if (err) { blit2.last_error = err; return -1; }
        blit2.desc_done++;
        n++;
    }
    blit2.desc_exec += (uint64_t)n;
    return n;
}

void blit2_stats_reset(void)
{
    blit2.px_rect = blit2.px_affine = blit2.px_written = blit2.px_read = blit2.px_dropped = 0;
    blit2.desc_exec = 0;
    blit2.est_cycles = 0;
    memset(blit2.ops_used, 0, sizeof(blit2.ops_used));
}

void blit2_stats_report(const char* tag)
{
    printf("[blit2 %s] desc=%llu  px: rect=%llu affine=%llu written=%llu read=%llu dropped=%llu"
           "  ops(solid/copy/key/blend/add/mod)=%llu/%llu/%llu/%llu/%llu/%llu  est_cycles=%llu\n",
           tag,
           (unsigned long long)blit2.desc_exec,
           (unsigned long long)blit2.px_rect, (unsigned long long)blit2.px_affine,
           (unsigned long long)blit2.px_written, (unsigned long long)blit2.px_read,
           (unsigned long long)blit2.px_dropped,
           (unsigned long long)blit2.ops_used[1], (unsigned long long)blit2.ops_used[2],
           (unsigned long long)blit2.ops_used[3], (unsigned long long)blit2.ops_used[4],
           (unsigned long long)blit2.ops_used[5], (unsigned long long)blit2.ops_used[6],
           (unsigned long long)blit2.est_cycles);
}

/* ---------------- 便捷发射 ---------------- */
int blit2_rect(int op, uint32_t src, uint32_t dst, int w, int h, int ss, int ds,
               uint32_t color, uint32_t key, int alpha)
{
    blit2.op = (uint32_t)op; blit2.src = src; blit2.dst = dst;
    blit2.w = (uint32_t)w; blit2.h = (uint32_t)h;
    blit2.ss = (uint32_t)ss; blit2.ds = (uint32_t)ds;
    blit2.color = color; blit2.key = key; blit2.alpha = (uint32_t)(alpha & 0xff);
    return blit2_exec();
}

int blit2_affine(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh, int ss, int ds,
                 int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                 int32_t u0, int32_t v0, int afop, int alpha)
{
    return blit2_affine_f(src, dst, bw, bh, sw, sh, ss, ds,
                          m00, m01, m10, m11, u0, v0, afop, alpha, 0u);
}

int blit2_affine_f(uint32_t src, uint32_t dst, int bw, int bh, int sw, int sh, int ss, int ds,
                   int32_t m00, int32_t m01, int32_t m10, int32_t m11,
                   int32_t u0, int32_t v0, int afop, int alpha, uint32_t flags)
{
    blit2.op = BL2_AFFINE; blit2.src = src; blit2.dst = dst;
    blit2.w = (uint32_t)bw; blit2.h = (uint32_t)bh;
    blit2.ss = (uint32_t)ss; blit2.ds = (uint32_t)ds;
    blit2.m00 = (uint32_t)m00; blit2.m01 = (uint32_t)m01;
    blit2.m10 = (uint32_t)m10; blit2.m11 = (uint32_t)m11;
    blit2.u0 = (uint32_t)u0; blit2.v0 = (uint32_t)v0;
    blit2.sw = (uint32_t)sw; blit2.sh = (uint32_t)sh;
    blit2.afop = (uint32_t)afop; blit2.alpha = (uint32_t)(alpha & 0xff);
    blit2.flags = flags;
    return blit2_exec();
}

/* ---------------- 自检（照搬 RTL TB 的 T4/T5/T6/T7 场景） ----------------
 * 注意：ddr 里的像素地址一律 base + row*stride(字节) + col*4。 */
static uint32_t st_rd(uint32_t addr) { return rd32(addr); }

static inline uint32_t PX(uint32_t base, int stride, int x, int y)
{
    return base + (uint32_t)y * (uint32_t)stride + (uint32_t)x * 4u;
}

int blit2_selftest(void)
{
    int errors = 0;
    const uint32_t SRC = DDR_BASE + 0x400000u;
    const uint32_t DST = DDR_BASE + 0xC10000u;
    const uint32_t DST2 = DDR_BASE + 0xC20000u;
    const int32_t ONE = 65536;
    int i, j;

    blit2_stats_reset();

    /* T4: affine identity(add) 到黑底 == copy（src/dst 都用 stride=32B） */
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            wr32(PX(SRC, 32, i, j), 0xFF000000u | (uint32_t)(0x20 + i * 8 + j));
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            wr32(PX(DST, 32, i, j), 0);
    if (blit2_affine(SRC, DST, 8, 8, 8, 8, 32, 32, ONE, 0, 0, ONE, 0, 0, AF_ADD, 255) != E_OK) {
        printf("FAIL T4: affine error\n"); errors++;
    }
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++) {
            uint32_t got = st_rd(PX(DST, 32, i, j)), want = st_rd(PX(SRC, 32, i, j));
            if ((got & 0x00FFFFFFu) != (want & 0x00FFFFFFu)) {
                printf("FAIL T4 (%d,%d): got %08x want %08x\n", i, j, got, want); errors++;
            }
        }
    if (!errors) printf("T4 affine identity ok\n");

    /* T5: 90 度旋转 m00=0,m01=-1,m10=1,m11=0,u0=7 -> dst(x,y) = src(uu=7-y, vv=x) */
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            wr32(PX(SRC, 32, i, j), 0xFF000000u | (uint32_t)(j * 16 + i));
    for (j = 0; j < 8; j++)
        for (i = 0; i < 8; i++)
            wr32(PX(DST, 32, i, j), 0);
    if (blit2_affine(SRC, DST, 8, 8, 8, 8, 32, 32, 0, -ONE, ONE, 0, 7 << 16, 0, AF_ADD, 255) != E_OK) {
        printf("FAIL T5: affine error\n"); errors++;
    }
    {
        int e0 = errors;
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                uint32_t got = st_rd(PX(DST, 32, i, j)) & 0x00FFFFFFu;
                uint32_t want = st_rd(PX(SRC, 32, 7 - j, i)) & 0x00FFFFFFu;   /* col=7-y, row=x */
                if (got != want) {
                    if (errors - e0 < 4)
                        printf("FAIL T5 (%d,%d): got %06x want %06x\n", i, j, got, want);
                    errors++;
                }
            }
        if (errors == e0) printf("T5 affine rot90 ok\n");
    }

    /* T6: 45 度 + 出界角（add, ga=200）：越界像素必须原样不动，界内必须写 */
    {
        const int32_t M = 46341;
        uint32_t dsnap[12 * 12];
        int e0 = errors, n_oob = 0, n_in = 0;
        for (j = 0; j < 12; j++)
            for (i = 0; i < 12; i++) {
                uint32_t c = 0xFF102030u + (uint32_t)(i + j * 12);
                wr32(PX(DST2, 64, i, j), c);
                dsnap[j * 12 + i] = c;
            }
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++)
                wr32(PX(SRC, 64, i, j), 0xFFFFFFFFu);     /* 源 stride 64B，与调用一致 */
        if (blit2_affine(SRC, DST2, 12, 12, 8, 8, 64, 64,
                         M, -M, M, M, 4 << 16, -(4 << 16), AF_ADD, 200) != E_OK) {
            printf("FAIL T6: affine error\n"); errors++;
        }
        for (j = 0; j < 12; j++)
            for (i = 0; i < 12; i++) {
                int32_t us = (4 << 16) + M * i + (-M) * j;
                int32_t vs = -(4 << 16) + M * i + M * j;
                int uu = us >> 16, vv = vs >> 16;
                uint32_t got = st_rd(PX(DST2, 64, i, j));
                if (!(uu >= 0 && uu < 8 && vv >= 0 && vv < 8)) {
                    n_oob++;
                    if (got != dsnap[j * 12 + i]) {
                        if (errors - e0 < 4)
                            printf("FAIL T6 oob (%d,%d) uu=%d vv=%d: %08x -> %08x\n",
                                   i, j, uu, vv, dsnap[j * 12 + i], got);
                        errors++;
                    }
                } else {
                    n_in++;
                    if ((got & 0x00FFFFFFu) == (dsnap[j * 12 + i] & 0x00FFFFFFu)) {
                        if (errors - e0 < 4)
                            printf("FAIL T6 in (%d,%d) uu=%d vv=%d not written\n", i, j, uu, vv);
                        errors++;
                    }
                }
            }
        if (errors == e0) printf("T6 affine rot45 + OOB ok (界内 %d / 越界 %d 像素)\n", n_in, n_oob);
    }

    /* T7: affine blend(afop=3) over real dst, ga=128 —— 用独立式子核对 */
    {
        int e0 = errors;
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                wr32(PX(SRC, 32, i, j), 0xC0204080u);
                wr32(PX(DST, 32, i, j), 0xFF102030u);
            }
        if (blit2_affine(SRC, DST, 8, 8, 8, 8, 32, 32, ONE, 0, 0, ONE, 0, 0, AF_BLEND, 128) != E_OK) {
            printf("FAIL T7: affine error\n"); errors++;
        }
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                uint32_t got = st_rd(PX(DST, 32, i, j));
                uint32_t a = (0xC0u * 128u + 127u) / 255u, ia = 255u - a;
                uint32_t sc = 0x204080u, dc = 0x102030u, want = 0xFF000000u, ch[3];
                int k;
                for (k = 0; k < 3; k++) {
                    uint32_t sv = (sc >> (16 - 8 * k)) & 0xFFu, dv = (dc >> (16 - 8 * k)) & 0xFFu;
                    uint32_t n = sv * a + dv * ia;
                    ch[k] = (n + (n >> 8) + 1u) >> 8;
                }
                want |= (ch[0] << 16) | (ch[1] << 8) | ch[2];
                if (got != want) {
                    if (errors - e0 < 4) printf("FAIL T7 (%d,%d): got %08x want %08x\n", i, j, got, want);
                    errors++;
                }
            }
        if (errors == e0) printf("T7 affine blend (ga=128) ok\n");
    }

    /* T8: flags bit0=wrap + bit1=opq(KEY写只) —— 4x4 源平铺到 8x8：
     *     非 key 的 texel 覆盖 dst，等于 key 的 texel 不写（保留下层），且全程不读 dst */
    {
        const uint32_t KEY = 0xFF00FF00u;
        int e0 = errors;
        uint32_t pread0;
        for (j = 0; j < 4; j++)
            for (i = 0; i < 4; i++)
                wr32(PX(SRC, 16, i, j), 0xFF000000u | (uint32_t)(0x11u * (uint32_t)(j * 4 + i + 1)));
        wr32(PX(SRC, 16, 1, 2), KEY);            /* 一个 key texel -> 该处应保留 dst */
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++)
                wr32(PX(DST, 32, i, j), 0xDEADBEEFu);
        blit2.key = KEY;
        pread0 = (uint32_t)blit2.px_read;
        if (blit2_affine_f(SRC, DST, 8, 8, 4, 4, 16, 32, ONE, 0, 0, ONE, 0, 0,
                           AF_BLEND, 255, 3u) != E_OK) {
            printf("FAIL T8: affine wrap/opq error %u\n", blit2.last_error); errors++;
        }
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                uint32_t got = st_rd(PX(DST, 32, i, j));
                uint32_t src = st_rd(PX(SRC, 16, i & 3, j & 3));
                uint32_t want = (src == KEY) ? 0xDEADBEEFu : src;
                if (got != want) {
                    if (errors - e0 < 4) printf("FAIL T8 (%d,%d): got %08x want %08x\n", i, j, got, want);
                    errors++;
                }
            }
        if ((uint32_t)blit2.px_read - pread0 != 16u) {
            printf("FAIL T8: opq affine read dst (px_read +%u, want 16)\n",
                   (unsigned)((uint32_t)blit2.px_read - pread0)); errors++;
        }
        if (errors == e0) printf("T8 affine wrap + keyed write-only ok (平铺/跳 key/不读 dst)\n");
    }

    /* T9: affine afop=6 MAX(lighten) —— 与 tb_blit_dma_v2 的 "affine afop=6 MAX"
     *     同式：out = max(dst, div255(src*a))，叠加不求和、不溢出；
     *     a==0 时不写（保留 dst）。*/
    {
        static const uint32_t S0 = 0xFF808080u, S1 = 0xFF804020u;
        static const uint32_t D0 = 0xFF202020u, D1 = 0xFFF0F0F0u;
        int e0 = errors, k;
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                wr32(PX(SRC, 32, i, j), (j < 4) ? S0 : S1);
                wr32(PX(DST, 32, i, j), (i < 4) ? D0 : D1);
            }
        /* 暗底取 src，亮底保 dst；两半都盖到 */
        if (blit2_affine(SRC, DST, 8, 8, 8, 8, 32, 32, ONE, 0, 0, ONE, 0, 0, AF_MAX, 255) != E_OK) {
            printf("FAIL T9: affine afop=6 error %u\n", blit2.last_error); errors++;
        }
        for (j = 0; j < 8; j++)
            for (i = 0; i < 8; i++) {
                uint32_t src = (j < 4) ? S0 : S1, dstc = (i < 4) ? D0 : D1;
                uint32_t got = st_rd(PX(DST, 32, i, j)), want = 0xFF000000u;
                uint32_t a = (255u * 255u + 127u);
                a = ((a + (a >> 8) + 1u) >> 8);
                for (k = 0; k < 3; k++) {
                    uint32_t sv = (src >> (16 - 8 * k)) & 0xFFu, dv = (dstc >> (16 - 8 * k)) & 0xFFu;
                    uint32_t n = sv * a + 127u, c = (n + (n >> 8) + 1u) >> 8;
                    want |= ((c > dv) ? c : dv) << (16 - 8 * k);
                }
                if (got != want) {
                    if (errors - e0 < 4) printf("FAIL T9 (%d,%d): got %08x want %08x\n", i, j, got, want);
                    errors++;
                }
            }
        /* a==0：整块不许动 */
        {
            uint32_t before = st_rd(PX(DST, 32, 3, 3));
            int e1 = errors;
            for (j = 0; j < 8; j++)
                for (i = 0; i < 8; i++) wr32(PX(SRC, 32, i, j), 0x00808080u);
            wr32(PX(DST, 32, 3, 3), 0xFF123456u);
            if (blit2_affine(SRC, DST, 8, 8, 8, 8, 32, 32, ONE, 0, 0, ONE, 0, 0, AF_MAX, 255) != E_OK) {
                printf("FAIL T9b: affine afop=6 error\n"); errors++;
            }
            if (st_rd(PX(DST, 32, 3, 3)) != 0xFF123456u) {
                printf("FAIL T9b: a=0 写了 dst (%08x)\n", st_rd(PX(DST, 32, 3, 3))); errors++;
            }
            (void)before; (void)e1;
        }
        if (errors == e0) printf("T9 affine afop=6 MAX (亮底取大/暗底取 src/不求和) ok\n");
    }

    if (!errors) printf("blit2_selftest: PASS\n");
    else printf("blit2_selftest: %d errors\n", errors);
    return errors;
}
