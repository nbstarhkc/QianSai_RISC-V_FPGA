/* gpu_soc P5 full-frame rendering: element sprites + CPU-injected descriptors.
 *
 * Every game needs content that is not a moving sprite: scrolling backgrounds,
 * HUD bars and text. Those are static-shape quads, so the CPU builds their
 * descriptors directly and injects them into the raster ring right after the
 * front end's sprite descriptors - one ring, one tail write, no copies.
 *
 * The frame: 200 bullets + a boss through the element path, plus a 640x180
 * background quad, a solid HUD bar and a run of glyph quads built by the CPU.
 * Verified by sampling the framebuffer where each class must have landed, plus
 * the descriptor accounting (emitted + injected == raster completed) and the
 * wall-clock frame cost.
 *
 * Results at GF_RESULT (0x00F00200): {'GFS1', bg_bad, bar_bad, glyph_bad,
 *   emitted, injected, frames, cycles_per_frame, faults}
 */
#include <stdint.h>
#include <math.h>
#include "memory.h"
#include "soc.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define U(o)   REG(SYSTEM_UART_0_IO_CTRL + (o))
#define V(o)   REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))
#define RA(o)  REG(IO_APB_SLAVE_0_INPUT + (o))
#define FE(o)  REG(IO_APB_SLAVE_0_INPUT + 0x800u + (o))

#define FB0        0x00100000u
#define ATLAS      0x00300000u
#define RING       0x00E00000u
#define GF_RESULT  0x00F00200u

#define W          640u
#define H          360u
#define STRIDE     (W * 4u)

#define TEX_BULLET (ATLAS + 0x0000u)   /* 16x16 */
#define TEX_BOSS   (ATLAS + 0x1000u)   /* 32x32 */
#define TEX_BG     (ATLAS + 0x2000u)   /* 64x36  -> stretched over the playfield */
#define TEX_FONT   (ATLAS + 0x3000u)   /* 8x8 glyph atlas, 4 glyphs */

#define BULLETS    200u
#define N_GLYPH    8u

static void tx(char c) { while (!((U(4) >> 16) & 255u)) { } U(0) = (uint8_t)c; }
static void msg(const char *p, uint32_t v)
{
    while (*p) tx(*p++);
    for (int n = 28; n >= 0; n -= 4) tx("0123456789abcdef"[(v >> n) & 15u]);
    tx('\r'); tx('\n');
}
static void sync_cache(void)
{
    __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}
static uint32_t ticks(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }

static int16_t a_cos[1024] __attribute__((section(".ddr_bss")));
static int16_t a_sin[1024] __attribute__((section(".ddr_bss")));
static uint32_t e_x[BULLETS] __attribute__((section(".ddr_bss")));
static uint32_t e_y[BULLETS] __attribute__((section(".ddr_bss")));
static uint32_t e_mv[BULLETS] __attribute__((section(".ddr_bss")));

/* background: a 64x36 gradient/dither field, magnified 10x over the playfield */
static void setup_assets(void)
{
    volatile uint32_t *b = (volatile uint32_t *)(uintptr_t)TEX_BULLET;
    volatile uint32_t *s = (volatile uint32_t *)(uintptr_t)TEX_BOSS;
    volatile uint32_t *g = (volatile uint32_t *)(uintptr_t)TEX_BG;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)TEX_FONT;
    uint32_t x, y;
    for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++) {
        int32_t dx = (int32_t)x - 8, dy = (int32_t)y - 8;
        uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
        b[y * 16u + x] = (r2 < 60u) ? (0xFF000000u | (0xE0u - x * 8u) << 16
                                       | (0x60u + y * 6u) << 8 | 0xFFu) : 0xFF000000u;
    }
    for (y = 0; y < 32u; y++) for (x = 0; x < 32u; x++)
        s[y * 32u + x] = ((x ^ y) & 4u) ? 0xFF80C0FFu : 0xFF204080u;
    for (y = 0; y < 36u; y++) for (x = 0; x < 64u; x++)
        g[y * 64u + x] = 0xFF000000u | (((x * 3u) & 0x3Fu) << 16)
                       | (((y * 5u) & 0x3Fu) << 8) | 0x40u;
    /* 4 glyphs (8x8), each a solid block in a distinct colour: 0x00 = filled */
    for (y = 0; y < 8u; y++) for (x = 0; x < 32u; x++) {
        uint32_t gl = x >> 3;
        f[y * 32u + x] = 0xFF000000u | ((0x40u + gl * 0x30u) << 16)
                       | ((0xFFu - gl * 0x30u) << 8) | 0xC0u;
    }
    for (x = 0; x < 1024u; x++) {
        double th = 6.283185307179586 * (double)x / 1024.0;
        int32_t c = (int32_t)(cos(th) * 32768.0), sn = (int32_t)(sin(th) * 32768.0);
        if (c > 32767) c = 32767;
        if (sn > 32767) sn = 32767;
        a_cos[x] = (int16_t)c; a_sin[x] = (int16_t)sn;
        FE(0x80) = x;
        FE(0x84) = ((uint32_t)(uint16_t)c << 16) | (uint16_t)sn;
    }
    /* shape 0: bullet 16x16 anchor 8,8 ; shape 1: boss 32x32 anchor 16,16 */
    FE(0x60) = 0; FE(0x64) = TEX_BULLET; FE(0x68) = (16u<<16)|16u;
    FE(0x6c) = (8u<<16)|8u; FE(0x70) = 0;
    FE(0x60) = 1; FE(0x64) = TEX_BOSS; FE(0x68) = (32u<<16)|32u;
    FE(0x6c) = (16u<<16)|16u; FE(0x70) = 0;
    for (x = 0; x < 16u; x++)
        FE(0xA0 + x*4u) = 0xFF000000u | ((x*16u) << 16) | ((255u - x*16u) << 8) | (x*8u);
    sync_cache();
}

/* CPU-built descriptor writers: index 0 = op word, layout as in §5.4 */
static void d_solid(uint32_t *w, uint32_t dst, uint32_t ww, uint32_t hh, uint32_t color)
{
    uint32_t i; for (i = 0; i < 20u; i++) w[i] = 0u;
    w[0] = 1u; w[2] = dst; w[3] = ww; w[4] = hh; w[6] = STRIDE; w[7] = color; w[10] = 32u;
}
static void d_uvquad(uint32_t *w, uint32_t tex, uint32_t tw, uint32_t th,
                     uint32_t dst, uint32_t ww, uint32_t hh,
                     int32_t dudx, int32_t dvdx, int32_t dudy, int32_t dvdy,
                     uint32_t tint)
{
    uint32_t i; for (i = 0; i < 20u; i++) w[i] = 0u;
    w[0] = 4u; w[1] = tex; w[2] = dst; w[3] = ww; w[4] = hh; w[5] = 0u; w[6] = STRIDE;
    w[10] = 32u; w[11] = (th << 16) | tw;
    w[12] = 0u; w[13] = 0u; w[14] = (uint32_t)dudx; w[15] = (uint32_t)dvdx;
    w[16] = (uint32_t)dudy; w[17] = (uint32_t)dvdy; w[18] = tint;
}

static void frame_test(void);
static void present(uint32_t fb)
{
    V(8) = fb; V(0x0c) = 1;
}

void main(void)
{
    msg("GPUSOC P5FR sig=", 0x47465331u);   /* "GFS1" */
    frame_test();
    for (;;) { }
}

static void frame_test(void)
{
    volatile uint32_t *res = (volatile uint32_t *)(uintptr_t)GF_RESULT;
    uint32_t i, k, bg_bad = 0, bar_bad = 0, glyph_bad = 0, faults = 0;
    uint32_t t0, t1, emitted, injected, frames = 0;
    volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)FB0;
    uint32_t w[20];

    present(FB0);
    setup_assets();

    RA(0x54) = 0; RA(0xb0) = RING; RA(0x54) = 1; RA(0xb4) = 0;

    /* element scene: a boss plus a ring of bullets streaming outwards */
    for (i = 0; i < BULLETS; i++) {
        uint32_t ang = (i * 1024u / BULLETS) & 1023u;
        int32_t c = a_cos[ang], s = a_sin[ang];
        int32_t px = (320 << 16) + (int32_t)(((int64_t)c * (30 << 16)) >> 15);
        int32_t py = (180 << 16) + (int32_t)(((int64_t)s * (30 << 16)) >> 15);
        int16_t vx = (int16_t)(((int32_t)c * 90) >> 15);
        int16_t vy = (int16_t)(((int32_t)s * 90) >> 15);
        e_x[i] = (uint32_t)px; e_y[i] = (uint32_t)py;
        e_mv[i] = ((uint32_t)(uint16_t)vy << 16) | (uint16_t)vx;
        FE(0x40) = i;
        FE(0x44) = e_x[i]; FE(0x48) = e_y[i]; FE(0x4c) = e_mv[i];
        FE(0x50) = (0u << 24) | ((ang & 255u) << 16) | (1u << 8)
                 | (((ang >> 8) & 3u) << 6) | (i & 15u);
    }
    FE(0x08) = BULLETS;
    FE(0x0c) = 320u << 16; FE(0x10) = 180u << 16;
    FE(0x14) = 8u << 16;   FE(0x18) = 8u << 16;
    FE(0x1c) = 640u << 16; FE(0x20) = 360u << 16;
    FE(0x24) = FB0; FE(0x28) = RING;
    sync_cache();

    t0 = ticks();
    /* ---- one frame ---- */
    for (k = 0; k < 3u; k++) {
        FE(0x2c) = 1u;
        while (!(FE(0x04) & (1u << 9))) { }
        while ((FE(0x04) & 511u) != 0u) (void)FE(0x30);
    }
    FE(0x2c) = 2u;                       /* element expand -> ring slots */
    while (!(FE(0x04) & (1u << 10))) { }
    emitted = FE(0x34);

    /* ---- CPU-injected non-sprite content, appended in the same ring ---- */
    {
        uint32_t slot = FE(0x3c) + emitted;   /* next free ring slot */
        uint32_t n = 0;
        /* background: 64x36 texture magnified 10x over a 640x180 playfield */
        d_uvquad(w, TEX_BG, 64, 36, FB0, 640, 180,
                 65536 * 64 / 640, 0, 0, 65536 * 36 / 180, 0xFFFFFFFFu);
        { volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(RING + slot * 80u);
          for (i = 0; i < 20u; i++) d[i] = w[i]; }
        slot++; n++;
        /* HUD bar: solid fill, 200x8 at (20,200) */
        d_solid(w, FB0 + 200u * STRIDE + 20u * 4u, 200, 8, 0xFF20E0FFu);
        { volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(RING + slot * 80u);
          for (i = 0; i < 20u; i++) d[i] = w[i]; }
        slot++; n++;
        /* glyph run: 8 glyphs, 8x8 texels each, drawn 3x at (40 + 24*j, 220) */
        for (k = 0; k < N_GLYPH; k++) {
            uint32_t gl = k & 3u;
            d_uvquad(w, TEX_FONT + gl * 32u, 8, 8,
                     FB0 + 220u * STRIDE + (40u + 24u * k) * 4u, 24, 24,
                     65536 / 3, 0, 0, 65536 / 3, 0xFFFFFFFFu);
            { volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(RING + slot * 80u);
              for (i = 0; i < 20u; i++) d[i] = w[i]; }
            slot++; n++;
        }
        injected = n;
        sync_cache();
        RA(0xb4) = FE(0x3c) + emitted + injected;
        while (RA(0x64) != FE(0x3c) + emitted + injected) { }
        frames = 1;
    }
    t1 = ticks();
    faults = (RA(0x58) >> 9) & 1u;

    /* ---- verify each class landed where it should ---- */
    sync_cache();
    for (i = 0; i < 200u; i++) {                 /* HUD bar interior */
        uint32_t px = fb[200u * W + 20u + i];
        if (px != 0xFF20E0FFu) bar_bad++;
    }
    for (i = 0; i < 100u; i++) {                 /* background sample row */
        uint32_t px = fb[60u * W + 100u + i];
        if (px == 0u || px == 0xFF000000u) bg_bad++;
    }
    for (k = 0; k < N_GLYPH; k++) {              /* glyph interior */
        uint32_t px = fb[228u * W + (44u + 24u * k)];
        if (px == 0u || px == 0xFF000000u) glyph_bad++;
    }

    msg("P5FR bg_bad=", bg_bad);
    msg("  bar_bad=", bar_bad);
    msg("  glyph_bad=", glyph_bad);
    msg("  emitted=", emitted);
    msg("  injected=", injected);
    msg("  cycles_per_frame=", t1 - t0);
    msg("  faults=", faults);
    res[0] = 0x31534647u;   /* GFS1 */
    res[1] = bg_bad;
    res[2] = bar_bad;
    res[3] = glyph_bad;
    res[4] = emitted;
    res[5] = injected;
    res[6] = frames;
    res[7] = t1 - t0;
    res[8] = faults;
    msg("P5FR verdict=", (bg_bad + bar_bad + glyph_bad + faults == 0) ? 1u : 0u);
}
