/* gpu_soc P2 raster acceptance: fixed operation table, HW FB0 vs CPU golden FB1.
 *
 * Exercises every pixel_operator op (fill/copy/alpha/rounded/add/mod/max),
 * keying, tint, the affine path (identity/scale/rotation/edges/off-screen),
 * per-block copy-vs-blend classification, and the perf flags (dual sampler,
 * WRP2, bg pipe) that must not change semantics. The golden renderer replicates
 * engine semantics bit-exactly: block chunking (cap 32 + 4 KiB boundary),
 * tint -> key -> blend order, per-block nonzero/partial classification.
 *
 * Rotation sprites are emitted as per-row descriptors: ring commands complete
 * strictly in order (Q_WAIT polls core done), which pins dst read/write
 * ordering; within one multi-row affine command the engine may overlap a later
 * row's background read with an earlier row's write (inherited engine
 * property), so overlapping-dst cases go through per-row commands.
 *
 * Result struct at RT_RESULT (0x00F00000) for OpenOCD readback:
 *   {magic 'RTS1', mismatches, first_off, first_hw, first_gold, op_faults,
 *    nops, pad}
 */
#include <stdint.h>
#include <math.h>
#include "memory.h"
#include "soc.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define U(o)   REG(SYSTEM_UART_0_IO_CTRL + (o))
#define V(o)   REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))
#define B(o)   REG(IO_APB_SLAVE_0_INPUT + (o))

#define FB0        0x00100000u   /* hardware target */
#define FB1        0x00200000u   /* golden target */
#define FB2        0x00400000u   /* display (kept static) */
#define ATLAS      0x00300000u   /* textures */
#define RING       0x00E00000u   /* descriptor ring, 64 slots x 4 KiB */
#define RT_RESULT  0x00F00000u

#define W          640u
#define H          360u
#define STRIDE     (W * 4u)

#define TEX_A      (ATLAS + 0x00000u)  /* 16x16 alpha ramp */
#define TEX_B      (ATLAS + 0x01000u)  /* 32x32 opaque checker */
#define TEX_C      (ATLAS + 0x02000u)  /* 16x16 opaque gradient */
#define TEX_D      (ATLAS + 0x03000u)  /* 8x8 opaque */
#define TEX_E      (ATLAS + 0x04000u)  /* 64x64 radial, partial alpha */
#define TEX_Z      (ATLAS + 0x08000u)  /* 16x16 fully transparent */

#define Q16(x)     ((int32_t)((x) * 65536.0))
#define FLAG_KEY   0x01u
#define FLAG_PIPE  0x0800u   /* bg pipe: four outstanding row reads */
#define FLAG_WRP2  0x1000u   /* two outstanding write bursts */
#define FLAG_DUAL  0x2000u   /* dual sampler */

/* ---------------- operation table (single source for HW and golden) -------- */
struct op {
    uint8_t  kind;        /* 0 fill, 1 copy, 2 blend, 3 affine */
    uint32_t src, dst, w, h, ss, ds, color, flags, key;
    uint32_t tex, tw, th, x, y;
    int32_t  u0, v0, dudx, dvdx, dudy, dvdy;
    uint32_t tint, add;
};
#define MAX_OPS 160
/* Too big for the 12 KiB OCR hot region: keep the table in DDR (.ddr_bss).
   Every entry is fully assigned by add_op before use, so NOLOAD is safe. */
static struct op ops[MAX_OPS] __attribute__((section(".ddr_bss")));
static uint32_t nops, op_faults;

static void add_op(struct op o) { if (nops < MAX_OPS) ops[nops++] = o; }

/* ---------------- UART ---------------- */
static void tx(char c) { while (!((U(4) >> 16) & 255u)) { } U(0) = (uint8_t)c; }

/* The VexRiscv D-cache is write-back: a plain fence does NOT clean dirty
   lines. DMA masters (ring fetch, engine, scanout) read DDR directly, so every
   CPU-written buffer a master will touch needs the 0x500f cache clean. */
static void sync_cache(void)
{
    __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}
static void msg(const char *p, uint32_t v)
{
    while (*p) tx(*p++);
    for (int n = 28; n >= 0; n -= 4) tx("0123456789abcdef"[(v >> n) & 15u]);
    tx('\r'); tx('\n');
}

/* ---------------- ring submit ---------------- */
static uint32_t ring_tail;

static void put(uint32_t i, uint32_t v)
{
    ((volatile uint32_t *)(uintptr_t)(RING + ring_tail * 80u))[i] = v;
}

static void submit(void)
{
    uint32_t guard = 0;
    sync_cache();                           /* descriptor words must reach DDR */
    ring_tail++;
    B(0xb4) = ring_tail;                    /* monotonic producer tail */
    while (B(0x64) != ring_tail) {
        if (++guard > 100000000u) { op_faults = 0xDEAD0001u; return; }
    }
    if (B(0x68) != 0) op_faults = B(0x68);
}

/* descriptor word order: 0 op, 1 src, 2 dst, 3 w, 4 h, 5 ss, 6 ds, 7 color,
 * 8 key, 9 flags, 10 cap, 11 tex{th,tw}, 12 u0, 13 v0, 14 du/dx, 15 dv/dx,
 * 16 du/dy, 17 dv/dy, 18 tint, 19 add */
static void emit(const struct op *o)
{
    put(0, o->kind + 1u);
    put(1, o->src); put(2, o->dst + o->y * STRIDE + o->x * 4u);
    put(3, o->w); put(4, o->h);
    put(5, o->ss); put(6, o->ds);
    put(7, o->color); put(8, o->key); put(9, o->flags); put(10, 32);
    put(11, (o->th << 16) | o->tw);
    put(12, (uint32_t)o->u0); put(13, (uint32_t)o->v0);
    put(14, (uint32_t)o->dudx); put(15, (uint32_t)o->dvdx);
    put(16, (uint32_t)o->dudy); put(17, (uint32_t)o->dvdy);
    put(18, o->tint); put(19, o->add);
    submit();
}

/* ---------------- textures (immutable once written) ---------------- */
static void fill_textures(void)
{
    volatile uint32_t *a = (volatile uint32_t *)(uintptr_t)TEX_A;
    volatile uint32_t *b = (volatile uint32_t *)(uintptr_t)TEX_B;
    volatile uint32_t *c = (volatile uint32_t *)(uintptr_t)TEX_C;
    volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)TEX_D;
    volatile uint32_t *e = (volatile uint32_t *)(uintptr_t)TEX_E;
    volatile uint32_t *z = (volatile uint32_t *)(uintptr_t)TEX_Z;
    uint32_t x, y;
    for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++) {
        uint32_t al = ((x + y) * 8u) & 255u;           /* includes 0 and 255 */
        a[y * 16u + x] = (al << 24) | ((0xE0u - x * 6u) << 16) | ((0x40u + y * 7u) << 8) | (x * 11u + y * 3u);
    }
    for (y = 0; y < 32u; y++) for (x = 0; x < 32u; x++)
        b[y * 32u + x] = ((x ^ y) & 1u) ? 0xFF80FF40u : 0xFF4020FFu;
    for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++)
        c[y * 16u + x] = 0xFF000000u | ((x * 16u) << 16) | ((y * 16u) << 8) | ((x + y) * 8u);
    for (y = 0; y < 8u; y++) for (x = 0; x < 8u; x++)
        d[y * 8u + x] = 0xFFFF8020u;
    for (y = 0; y < 64u; y++) for (x = 0; x < 64u; x++) {
        int32_t dx = (int32_t)x - 32, dy = (int32_t)y - 32;
        uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
        uint32_t al = r2 < 900u ? 255u : (r2 < 1600u ? 255u - (r2 - 900u) / 3u : 0u);
        e[y * 64u + x] = (al << 24) | ((255u - x * 2u) << 16) | ((y * 3u) << 8) | 0x60u;
    }
    for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++) z[y * 16u + x] = 0u;
}

/* ---------------- CPU golden (bit-exact engine semantics) ---------------- */

static uint32_t g_key, g_flags, g_add, g_tint;

static inline uint8_t div255(uint32_t n) { return (uint8_t)((n + (n >> 8) + 1) >> 8); }
static inline uint32_t satadd8(uint32_t a, uint32_t b)
{ uint32_t s = a + b; return s > 255u ? 255u : s; }

static inline uint32_t tint_px(uint32_t p)
{
    uint32_t add31 = g_add & 0x80000000u;
    uint32_t ta = (add31 && ((g_add >> 24) & 7u) == 5u) ? 255u : (g_tint >> 24) & 255u;
    uint32_t a = div255((p >> 24) * ta + (add31 ? 127u : 0u));
    uint32_t r = satadd8(div255((p >> 16 & 255u) * ((g_tint >> 16) & 255u)), (g_add >> 16) & 255u);
    uint32_t g = satadd8(div255((p >>  8 & 255u) * ((g_tint >>  8) & 255u)), (g_add >>  8) & 255u);
    uint32_t b = satadd8(div255((p       & 255u) * ( g_tint        & 255u)),  g_add        & 255u);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static inline uint32_t op_blend(uint32_t src, uint32_t dst, uint32_t op, int rounding)
{
    uint32_t a = (src >> 24) & 255u, ia = 255u - a;
    uint32_t rnd = rounding ? 127u : 0u;
    if (op == 4u) {
        uint32_t r = div255((src >> 16 & 255u) * a + rnd) + (dst >> 16 & 255u);
        uint32_t g = div255((src >>  8 & 255u) * a + rnd) + (dst >>  8 & 255u);
        uint32_t b = div255((src       & 255u) * a + rnd) + (dst       & 255u);
        r = r > 255u ? 255u : r; g = g > 255u ? 255u : g; b = b > 255u ? 255u : b;
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    if (op == 5u) {
        uint32_t r = div255((src >> 16 & 255u) * (dst >> 16 & 255u) + rnd);
        uint32_t g = div255((src >>  8 & 255u) * (dst >>  8 & 255u) + rnd);
        uint32_t b = div255((src       & 255u) * (dst       & 255u) + rnd);
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    if (op == 6u) {
        uint32_t r = div255((src >> 16 & 255u) * a + rnd), dr = (dst >> 16) & 255u;
        uint32_t g = div255((src >>  8 & 255u) * a + rnd), dg = (dst >>  8) & 255u;
        uint32_t b = div255((src       & 255u) * a + rnd), db = dst & 255u;
        return 0xFF000000u | ((r > dr ? r : dr) << 16) | ((g > dg ? g : dg) << 8) | (b > db ? b : db);
    }
    uint32_t r = div255((src >> 16 & 255u) * a + (dst >> 16 & 255u) * ia + rnd);
    uint32_t g = div255((src >>  8 & 255u) * a + (dst >>  8 & 255u) * ia + rnd);
    uint32_t b = div255((src       & 255u) * a + (dst       & 255u) * ia + rnd);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline uint32_t keyed(uint32_t px, uint32_t affine)
{
    if ((g_flags & FLAG_KEY) && (px & 0xFFFFFFu) == (g_key & 0xFFFFFFu)) return 0;
    if (affine && ((px >> 24) == 0u)) return 0;          /* alpha_key */
    return 1;
}

static void golden_rect(const struct op *o)
{
    volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)o->dst;
    uint32_t row;
    for (row = 0; row < o->h; row++) {
        uint32_t srow = o->src + row * o->ss;
        uint32_t dofs = (o->y + row) * (o->ds >> 2);
        uint32_t pos = 0;
        while (pos < o->w) {
            uint32_t sa = srow + pos * 4u;
            uint32_t da = (dofs + o->x + pos) * 4u;
            uint32_t chunk = (o->w - pos) < 32u ? (o->w - pos) : 32u;
            uint32_t i;
            if (chunk > ((4096u - (da & 4095u)) >> 2)) chunk = (4096u - (da & 4095u)) >> 2;
            if ((o->kind == 1u || o->kind == 2u) &&
                chunk > ((4096u - (sa & 4095u)) >> 2)) chunk = (4096u - (sa & 4095u)) >> 2;
            for (i = 0; i < chunk; i++) {
                volatile uint32_t *d = &fb[dofs + o->x + pos + i];
                if (o->kind == 0u) *d = o->color;
                else if (o->kind == 1u) {
                    uint32_t s = REG(sa + i * 4u);
                    if (keyed(s, 0)) *d = s;
                } else {
                    uint32_t s = REG(sa + i * 4u);
                    if (keyed(s, 0)) *d = op_blend(s, *d, 2u, 0);
                }
            }
            pos += chunk;
        }
    }
}

static void golden_affine(const struct op *o)
{
    const volatile uint32_t *tp = (const volatile uint32_t *)(uintptr_t)o->tex;
    volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)o->dst;
    int32_t su, sv;
    uint32_t op = (g_add & 0x80000000u) ? ((g_add >> 24) & 7u) : 2u;
    uint32_t y;
    for (y = 0; y < o->h; y++) {
        /* row start = u0 + dudy*y, mod 2^32 (matches engine accumulation) */
        su = (int32_t)((uint32_t)o->u0 + (uint32_t)o->dudy * y);
        sv = (int32_t)((uint32_t)o->v0 + (uint32_t)o->dvdy * y);
        uint32_t dofs = (o->y + y) * (o->ds >> 2);
        uint32_t pos = 0;
        while (pos < o->w) {
            uint32_t da = (dofs + o->x + pos) * 4u;
            uint32_t chunk = (o->w - pos) < 32u ? (o->w - pos) : 32u;
            uint32_t px[256];
            uint32_t nonzero = 0, partial = 0, i;
            if (chunk > ((4096u - (da & 4095u)) >> 2)) chunk = (4096u - (da & 4095u)) >> 2;
            for (i = 0; i < chunk; i++) {
                uint32_t ui = (uint32_t)su, vi = (uint32_t)sv, t = 0;
                if (!(ui & 0x80000000u) && ((ui >> 16) & 0x7FFFu) < o->tw &&
                    !(vi & 0x80000000u) && ((vi >> 16) & 0x7FFFu) < o->th)
                    t = tp[((vi >> 16) & 63u) * o->tw + ((ui >> 16) & 63u)];
                px[i] = tint_px(t);
                if ((px[i] >> 24) != 0u) {
                    nonzero = 1;
                    if ((px[i] >> 24) != 255u || ((g_add & 0x80000000u) && op >= 4u))
                        partial = 1;
                }
                su += o->dudx; sv += o->dvdx;
            }
            if (nonzero) {
                for (i = 0; i < chunk; i++) {
                    volatile uint32_t *d = &fb[dofs + o->x + pos + i];
                    if (!partial) { if (keyed(px[i], 1)) *d = px[i]; }
                    else if (keyed(px[i], 1))
                        *d = op_blend(px[i], *d, op, (g_add & 0x80000000u) ? 1 : 0);
                }
            }
            pos += chunk;
        }
    }
}

static void golden_run(void)
{
    uint32_t k;
    for (k = 0; k < nops; k++) {
        struct op c = ops[k];
        const struct op *o = &c;
        c.dst = FB1;                       /* golden replays onto FB1 */
        g_key = o->key; g_flags = o->flags; g_add = o->add; g_tint = o->tint;
        if (o->kind == 3u) golden_affine(o); else golden_rect(o);
    }
}

/* ---------------- operation table ---------------- */

/* Helpers fill every field the engine checks; the descriptor's src word IS the
   texture base for affine ops, and ds must satisfy ds >= w*4. */
static struct op base_op(void)
{
    struct op o = {0};
    o.ds = STRIDE; o.tint = 0xFFFFFFFFu;
    return o;
}
static void add_fill(uint32_t color)
{
    struct op o = base_op(); o.kind = 0; o.dst = FB0; o.w = W; o.h = H; o.color = color;
    add_op(o);
}
static void add_copy(uint32_t src, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t ss)
{
    struct op o = base_op(); o.kind = 1; o.src = src; o.dst = FB0;
    o.x = x; o.y = y; o.w = w; o.h = h; o.ss = ss; add_op(o);
}
static void add_blend(uint32_t src, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t ss)
{
    struct op o = base_op(); o.kind = 2; o.src = src; o.dst = FB0;
    o.x = x; o.y = y; o.w = w; o.h = h; o.ss = ss; add_op(o);
}
static void add_aff(uint32_t tex, uint32_t tw, uint32_t th,
                    uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    int32_t u0, int32_t v0, int32_t dudx, int32_t dvdx,
                    int32_t dudy, int32_t dvdy)
{
    struct op o = base_op(); o.kind = 3; o.src = tex; o.tex = tex;
    o.tw = tw; o.th = th; o.dst = FB0;
    o.x = x; o.y = y; o.w = w; o.h = h;
    o.u0 = u0; o.v0 = v0; o.dudx = dudx; o.dvdx = dvdx; o.dudy = dudy; o.dvdy = dvdy;
    add_op(o);
}

static void build_ops(void)
{
    uint32_t r;

    /* 0: full-screen fill establishes a known base on FB0 (golden replays it) */
    add_fill(0xFF204060u);

    /* 1: opaque copy (w > texture row, reads flow into the next atlas rows) */
    add_copy(TEX_B, 100, 80, 64, 48, 256u);

    /* 2: alpha blend rect from the alpha-ramp texture, wide rows */
    add_blend(TEX_A, 200, 100, 128, 64, 512u);

    /* 3: affine identity 16x16 */
    add_aff(TEX_A, 16, 16, 50, 50, 16, 16, 0, 0, Q16(1.0), 0, 0, Q16(1.0));

    /* 4: keying (key = rgb of TEX_A(4,4)) */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 80; o.y = 50; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0); o.flags = FLAG_KEY;
      o.key = 0xFF000000u | ((0xE0u - 24u) << 16) | ((0x40u + 28u) << 8) | (44u + 12u);
      add_op(o); }

    /* 5: tint multiply */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_C; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 110; o.y = 50; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0); o.tint = 0xFF804020u; add_op(o); }

    /* 6: scale 0.5x of TEX_B (dvdx=0: rows disjoint -> single command) */
    add_aff(TEX_B, 32, 32, 140, 50, 16, 16, 0, 0, Q16(2.0), 0, 0, Q16(2.0));

    /* 7: scale 8x of TEX_D (sparse sampling) */
    add_aff(TEX_D, 8, 8, 170, 50, 64, 64, 0, 0, Q16(0.125), 0, 0, Q16(0.125));

    /* 8: scale 0.1x of TEX_C (du tiny) */
    add_aff(TEX_C, 16, 16, 240, 50, 160, 160, 0, 0, Q16(0.1), 0, 0, Q16(0.1));

    /* 9: partial off-screen (negative u0/v0 -> transparent outside) */
    add_aff(TEX_C, 16, 16, 0, 0, 16, 16, Q16(-8.0), Q16(-8.0), Q16(1.0), 0, 0, Q16(1.0));

    /* 10: texture edge walk (u exits through the tw boundary) */
    add_aff(TEX_C, 16, 16, 20, 120, 32, 16, Q16(8.0), Q16(4.0), Q16(0.5), 0, 0, Q16(1.0));

    /* 11: add blend (op4), bg pipe on */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 180; o.y = 55; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0);
      o.add = (4u << 24) | 0x80000000u; o.flags = FLAG_PIPE; add_op(o); }

    /* 12: max blend (op6), WRP2 on */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 210; o.y = 55; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0);
      o.add = (6u << 24) | 0x80000000u; o.flags = FLAG_WRP2; add_op(o); }

    /* 13: modulate (op5, alpha multiplied by ff) */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 240; o.y = 55; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0);
      o.tint = 0xFFC08040u; o.add = (5u << 24) | 0x80000000u; add_op(o); }

    /* 14: rounded blend (op3) */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 270; o.y = 55; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0);
      o.add = (3u << 24) | 0x80000000u; add_op(o); }

    /* 15: affine floor blend (add[31]=0), half tint alpha -> all partial */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_B; o.tw = 32; o.th = 32;
      o.dst = FB0; o.x = 300; o.y = 55; o.w = 32; o.h = 32;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0); o.tint = 0x80FFFFFFu; add_op(o); }

    /* 16: dual sampler over the identity draw */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 350; o.y = 50; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0); o.flags = FLAG_DUAL; add_op(o); }

    /* 17: fully transparent sprite (every block skipped) */
    add_aff(TEX_Z, 16, 16, 380, 50, 16, 16, 0, 0, Q16(1.0), 0, 0, Q16(1.0));

    /* 18: wide sprite crossing 4 KiB boundaries repeatedly */
    add_aff(TEX_C, 16, 16, 395, 50, 220, 40, 0, 0, Q16(0.05), 0, 0, Q16(0.2));

    /* 19: key combined with blend */
    { struct op o = base_op(); o.kind = 3; o.src = o.tex = TEX_A; o.tw = 16; o.th = 16;
      o.dst = FB0; o.x = 30; o.y = 150; o.w = 16; o.h = 16;
      o.dudx = Q16(1.0); o.dvdy = Q16(1.0); o.tint = 0x80FFFFFFu;
      o.flags = FLAG_KEY;
      o.key = 0xFF000000u | ((0xE0u - 8u) << 16) | ((0x40u + 56u) << 8) | (8u * 11u + 56u * 3u);
      add_op(o); }

    /* 20..43: rotation 45 degrees of TEX_B, per-row descriptors (h=1). The
     * per-row u0/v0 fold dudy/dvdy at build time; engine order between ring
     * commands is strict, so overlapping dst across rows stays deterministic. */
    for (r = 0; r < 24u; r++) {
        add_aff(TEX_B, 32, 32, 400, 100 + r, 24, 1,
                (int32_t)((-0.2631 + 0.7071 * (double)r) * 65536.0),
                (int32_t)((16.0 + 0.7071 * (double)r) * 65536.0),
                Q16(0.7071), Q16(-0.7071), Q16(0.7071), Q16(0.7071));
    }

    /* 44..75: 64x64 radial (partial alpha), scaled 2x, per row */
    for (r = 0; r < 32u; r++) {
        add_aff(TEX_E, 64, 64, 500, 80 + r, 64, 1,
                0, (int32_t)(r * 2u * 65536u), Q16(0.5), 0, 0, Q16(2.0));
    }
}

static void frontend_test(void);

void main(void)
{
    uint32_t i, k, mism = 0, first_off = 0, first_hw = 0, first_gd = 0;
    volatile uint32_t *res = (volatile uint32_t *)(uintptr_t)RT_RESULT;

    msg("GPUSOC P2RT sig=", 0x52545331u);   /* "RTS1" */

    /* static display frame on FB2 while FB0/FB1 are test targets */
    {
        volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)FB2;
        for (i = 0; i < W * H; i++) fb[i] = 0xFF303030u;
        V(8) = FB2; V(0x0c) = 1;
    }

    fill_textures();
    sync_cache();                           /* engine cache-preload reads DDR */

    B(0x54) = 0;
    B(0xb0) = RING;
    ring_tail = 0;
    B(0x54) = 1;

    build_ops();

    /* hardware pass: descriptors from the table */
    {
        uint32_t fail_k = 0xFFFFFFFFu;
        for (k = 0; k < nops && op_faults == 0; k++) {
            emit(&ops[k]);
            if (op_faults) fail_k = k;
        }
        msg("RT hw descs=", ring_tail);
        msg("  engine error=", op_faults);
        msg("  fault at op=", fail_k);
        res[7] = fail_k;                   /* 0xFFFFFFFF = no fault */
    }

    /* golden pass on FB1 */
    {
        volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)FB1;
        for (i = 0; i < W * H; i++) fb[i] = 0xDEADBEEFu;   /* poison unwritten */
    }
    golden_run();

    /* compare */
    sync_cache();                           /* drop CPU dirt before FB reads */
    {
        volatile uint32_t *hw = (volatile uint32_t *)(uintptr_t)FB0;
        volatile uint32_t *gd = (volatile uint32_t *)(uintptr_t)FB1;
        for (i = 0; i < W * H; i++) {
            if (hw[i] != gd[i]) {
                if (mism == 0) { first_off = i; first_hw = hw[i]; first_gd = gd[i]; }
                mism++;
            }
        }
    }
    msg("RT mismatches=", mism);
    msg("  first_off=", first_off);
    msg("  hw=", first_hw);
    msg("  gd=", first_gd);

    res[0] = 0x31535452u;
    res[1] = mism;
    res[2] = first_off;
    res[3] = first_hw;
    res[4] = first_gd;
    res[5] = op_faults;
    res[6] = ring_tail;
    msg("RT verdict=", (mism == 0 && op_faults == 0) ? 1u : 0u);

    /* ================= P3: GPU front end acceptance ================= */
    frontend_test();

    for (;;) { }
}

/* ================= P3: GPU front end acceptance =================
 *
 * 64 test elements (mixed valid/invalid/off-screen/hit/oob, angles 0..1023,
 * three shapes), one motion step, one expand frame. The CPU golden applies the
 * same motion math, then builds the expected 20-word descriptor per element
 * with the frozen conventions; descriptor stream and element-table readback
 * are compared word-exactly. Results land at RT_RESULT+32:
 *   {'FES1', desc_mism, elem_mism, events_seen, first_off, first_hw, first_gd, emitted}
 */
#define FE(o)  REG(IO_APB_SLAVE_0_INPUT + 0x800u + (o))
#define FE_OUT 0x00E80000u
#define FE_N   64u

static int16_t fe_sin[1024], fe_cos[1024];
static uint32_t fe_ex[FE_N], fe_ey[FE_N], fe_e2[FE_N], fe_e3[FE_N];

static void frontend_test(void)
{
    volatile uint32_t *res = (volatile uint32_t *)(uintptr_t)RT_RESULT;
    uint32_t i, desc_mism = 0, elem_mism = 0, events = 0;
    uint32_t first_off = 0, first_hw = 0, first_gd = 0, emitted = 0;

    msg("FE sig=", 0x31454647u);

    /* angle table: theta = i*2pi/1024, Q1.15 */
    for (i = 0; i < 1024u; i++) {
        double th = 6.283185307179586 * (double)i / 1024.0;
        int32_t c = (int32_t)(cos(th) * 32768.0);
        int32_t s = (int32_t)(sin(th) * 32768.0);
        if (c > 32767) c = 32767;
        if (s > 32767) s = 32767;
        fe_cos[i] = (int16_t)c; fe_sin[i] = (int16_t)s;
        FE(0x80) = i; FE(0x84) = ((uint32_t)(uint16_t)c << 16) | (uint16_t)s;
    }
    /* shapes: 0=TEX_A 16x16 anchor 8,8; 1=TEX_B 32x32 anchor 16,16; 2=TEX_D 8x8 */
    FE(0x60) = 0; FE(0x64) = TEX_A; FE(0x68) = (16u<<16)|16u; FE(0x6c) = (8u<<16)|8u; FE(0x70) = 0;
    FE(0x60) = 1; FE(0x64) = TEX_B; FE(0x68) = (32u<<16)|32u; FE(0x6c) = (16u<<16)|16u; FE(0x70) = 0;
    FE(0x60) = 2; FE(0x64) = TEX_D; FE(0x68) = (8u<<16)|8u; FE(0x6c) = (4u<<16)|4u; FE(0x70) = 0;
    /* palette */
    for (i = 0; i < 16u; i++) FE(0xA0 + i*4u) = 0xFF000000u | (i*16u << 16) | (255u - i*16u) << 8 | (i*8u);

    /* elements: x,y Q16.16; motion step mx,my Q8.8; w3 meta */
    for (i = 0; i < FE_N; i++) {
        uint32_t shape = i % 3u;
        uint32_t color = (i * 5u) & 15u;
        uint32_t ang = (i * 137u) & 1023u;             /* spread directions */
        uint32_t flags = (i % 8u == 7u) ? 0u : 1u;     /* every 8th invalid */
        int32_t px, py;
        int16_t mvx = (int16_t)((i * 37u) & 255u) - 128;
        int16_t mvy = (int16_t)((i * 53u) & 255u) - 128;
        if (i == 60u) { px = 320u << 16; py = 180u << 16; flags = 1u; }        /* hit */
        else if (i == 61u) { px = 5000u << 16; py = 100u << 16; flags = 1u; }  /* oob */
        else if (i == 62u) { px = -300 * 65536; py = -40 * 65536; flags = 1u; } /* off-screen */
        else if (i == 63u) { px = 600u << 16; py = 330u << 16; flags = 1u; }   /* partial clip */
        else { px = (int32_t)((i % 10u) * 60u) << 16; py = (int32_t)((i / 10u) * 45u) << 16; }
        fe_ex[i] = (uint32_t)px; fe_ey[i] = (uint32_t)py;
        fe_e2[i] = ((uint32_t)(uint16_t)mvy << 16) | (uint16_t)mvx;
        fe_e3[i] = (shape << 24) | ((ang & 255u) << 16) | (flags << 8) | (((ang >> 8) & 3u) << 6) | color;
        FE(0x40) = i; FE(0x44) = fe_ex[i]; FE(0x48) = fe_ey[i];
        FE(0x4c) = fe_e2[i]; FE(0x50) = fe_e3[i];
    }

    FE(0x0c) = 320u << 16; FE(0x10) = 180u << 16;   /* player */
    FE(0x14) = 8u << 16;   FE(0x18) = 8u << 16;     /* half extents */
    FE(0x1c) = 640u << 16; FE(0x20) = 360u << 16;   /* oob bounds (Q16.16) */
    FE(0x24) = FB2;        FE(0x28) = FE_OUT;
    FE(0x08) = FE_N;

    /* one motion step; status: [0]=done_m? NO: [8:0]=ev_count, [9]=done_m,
       [10]=done_x, [11]=ev_ovf (see ge_frontend status packing) */
    if (FE(0x08) != FE_N) res[20] = 0x11;          /* cfg_n write did not stick */
    FE(0x2c) = 1u;
    while (!(FE(0x04) & (1u << 9))) { }
    /* element readback vs golden motion */
    for (i = 0; i < FE_N; i++) {
        int32_t mvx = (int16_t)(fe_e2[i] & 0xFFFFu);
        int32_t mvy = (int16_t)(fe_e2[i] >> 16);
        uint32_t ex = fe_ex[i] + ((uint32_t)mvx << 8);
        uint32_t ey = fe_ey[i] + ((uint32_t)mvy << 8);
        /* replicate RTL flags update */
        uint32_t oflags = (fe_e3[i] >> 8) & 255u;
        int32_t sx = (int32_t)ex, sy = (int32_t)ey;
        int oob = (sx > (int32_t)(640u<<16) || sx < -(int32_t)(640u<<16) ||
                   sy > (int32_t)(360u<<16) || sy < -(int32_t)(360u<<16));
        int32_t dxp = sx - (int32_t)(320u<<16), dyp = sy - (int32_t)(180u<<16);
        int hit = !oob && dxp <= (int32_t)(8u<<16) && dxp >= -(int32_t)(8u<<16) &&
                         dyp <= (int32_t)(8u<<16) && dyp >= -(int32_t)(8u<<16);
        uint32_t nflags = oob ? ((oflags & 0xF8u) | 4u | (oflags & 2u))
                              : ((oflags & 0xFDu) | (hit ? 2u : 0u));
        FE(0x40) = i;
        if (FE(0x44) != ex || FE(0x48) != ey || FE(0x50) != ((fe_e3[i] & 0xFFFF0000u) | (nflags << 8) | (fe_e3[i] & 0xFFu)))
            elem_mism++;
        fe_ex[i] = ex; fe_ey[i] = ey;   /* expand golden uses post-motion state */
        fe_e3[i] = (fe_e3[i] & 0xFFFF0000u) | (nflags << 8) | (fe_e3[i] & 0xFFu);
    }

    res[20] |= 0x22;                               /* motion done */
    /* one expand frame */
    FE(0x2c) = 2u;
    while (!(FE(0x04) & (1u << 10))) { }
    res[20] |= 0x44;                               /* expand done */
    events = FE(0x04) & 511u;   /* ev_count is status[8:0] */

    /* golden expand on FB1-copy rules: build expected descriptors */
    {
        static uint32_t gd[FE_N * 20u] __attribute__((section(".ddr_bss")));
        uint32_t n = 0, k;
        for (i = 0; i < FE_N; i++) {
            uint32_t e3 = fe_e3[i];
            uint32_t flags = (e3 >> 8) & 0xFFu;
            if (!(flags & 1u)) continue;
            uint32_t shape = e3 >> 24;
            uint32_t tw = (shape == 0u) ? 16u : (shape == 1u) ? 32u : 8u;
            uint32_t th = tw;
            uint32_t ax = (shape == 0u) ? 8u : (shape == 1u) ? 16u : 4u;
            uint32_t ay = ax;
            uint32_t tex = (shape == 0u) ? TEX_A : (shape == 1u) ? TEX_B : TEX_D;
            uint32_t ang = ((e3 >> 6) & 3u) << 8 | ((e3 >> 16) & 255u);
            int32_t c = fe_cos[ang], s = fe_sin[ang];
            int32_t dudx = c << 1, dudy = s << 1, dvdx = -(s << 1), dvdy = c << 1;
            int32_t scr_x = (int32_t)fe_ex[i] >> 16, scr_y = (int32_t)fe_ey[i] >> 16;
            int32_t dsx = scr_x - (int32_t)ax, dsy = scr_y - (int32_t)ay;
            /* clip to the screen, exactly like ge_frontend */
            int32_t dx0 = dsx < 0 ? -dsx : 0, dy0 = dsy < 0 ? -dsy : 0;
            int32_t dx1 = (dsx + (int32_t)tw) - 640, dy1 = (dsy + (int32_t)th) - 360;
            if (dx1 < 0) dx1 = 0;
            if (dy1 < 0) dy1 = 0;
            int32_t vis_w = (int32_t)tw - dx0 - dx1, vis_h = (int32_t)th - dy0 - dy1;
            if (vis_w <= 0 || vis_h <= 0) continue;
            int32_t cdsx = dsx + dx0, cdsy = dsy + dy0;
            dsx = cdsx; dsy = cdsy; tw = (uint32_t)vis_w; th = (uint32_t)vis_h;
            u0v = (uint32_t)(((int32_t)ax << 16) + dx0 * dudx);
            v0v = (uint32_t)(((int32_t)ay << 16) + dy0 * dvdy);
            uint32_t color = e3 & 15u;
            uint32_t u0v, v0v;
            uint32_t *d = &gd[n * 20u];
            d[0]=4u; d[1]=tex;
            d[2]=FB2 + ((uint32_t)dsy << 11) + ((uint32_t)dsy << 9) + ((uint32_t)dsx << 2);
            d[3]=tw; d[4]=th; d[5]=0u; d[6]=2560u; d[7]=0u; d[8]=0u; d[9]=0u; d[10]=32u;
            d[11]=(th<<16)|tw; d[12]=u0v; d[13]=v0v;
            d[14]=(uint32_t)dudx; d[15]=(uint32_t)dvdx; d[16]=(uint32_t)dudy; d[17]=(uint32_t)dvdy;
            d[18]=0xFF000000u | (color*16u << 16) | ((255u - color*16u) << 8) | (color*8u);
            d[19]=0u;
            n++;
        }
        emitted = n;
        sync_cache();                   /* drop CPU dirt before reading DDR */
        /* compare against the hardware stream */
        {
            const volatile uint32_t *hw = (const volatile uint32_t *)(uintptr_t)FE_OUT;
            for (k = 0; k < n * 20u; k++) {
                if (hw[k] != gd[k]) {
                    if (desc_mism == 0) { first_off = k; first_hw = hw[k]; first_gd = gd[k]; }
                    desc_mism++;
                }
            }
        }
    }

    msg("FE desc_mism=", desc_mism);
    msg("  elem_mism=", elem_mism);
    msg("  events=", events);
    msg("  emitted=", emitted);
    res[8] = 0x31534546u;   /* FES1 */
    res[9] = desc_mism;
    res[10] = elem_mism;
    res[11] = events;
    res[12] = first_off;
    res[13] = first_hw;
    res[14] = first_gd;
    res[15] = emitted;
}
