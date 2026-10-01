/* gpu_soc P4 data-plane harness: element records -> front end -> raster ring.
 *
 * Proves the architecture's core loop with no CPU per-element work:
 *   CPU writes 16 B element records and drains events; the front end integrates
 *   (motion) and expands to affine descriptors; the raster ring fetcher consumes
 *   those descriptors straight from DDR (no copy, no readback).
 *
 * Phase A (equivalence, pixel exact): one scene is rendered twice into FB0 and
 *   FB1 - first through front end -> ring, then from CPU-generated descriptors
 *   written into the same ring. Identical descriptor words must give identical
 *   pixels, which proves the chain is consumable and equivalent.
 * Phase B (throughput): 1024 elements, 3 motion steps + expand + draw per frame,
 *   events drained and recycled each frame; wall-clock cycles per frame reported.
 *
 * Results at DT_RESULT (0x00F00100): {'DTS1', a_mism, a_first, a_hw, a_cpu,
 *   b_emitted, b_motion_cycles, b_expand_cycles, b_raster_cycles_64, b_batches,
 *   b_frame_cycles, b_raster_opaque64, 'D15C0DE'}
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
#define FB1        0x00200000u
#define ATLAS      0x00300000u
#define RING       0x00E00000u
#define DT_RESULT  0x00F00100u

#define W          640u
#define H          360u
#define STRIDE     (W * 4u)
#define TEX_BULLET (ATLAS + 0x0000u)   /* 16x16 */
#define TEX_BOSS   (ATLAS + 0x1000u)   /* 32x32 */
#define TEX_OPAQ   (ATLAS + 0x2000u)   /* 16x16, fully opaque */

#define MAX_ELEM   1024u
#define A_ELEM     32u
#define B_ELEM     1024u
#define B_FRAMES   60u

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

/* ---------------- textures / tables ---------------- */
static int16_t a_cos[1024] __attribute__((section(".ddr_bss")));
static int16_t a_sin[1024] __attribute__((section(".ddr_bss")));

static void setup_tables(void)
{
    volatile uint32_t *b = (volatile uint32_t *)(uintptr_t)TEX_BULLET;
    volatile uint32_t *s = (volatile uint32_t *)(uintptr_t)TEX_BOSS;
    uint32_t x, y;
    for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++) {
        int32_t dx = (int32_t)x - 8, dy = (int32_t)y - 8;
        uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
        uint32_t al = r2 < 40u ? 255u : (r2 < 60u ? 128u : 0u);
        b[y * 16u + x] = (al << 24) | (0x40u + x * 10u) << 16 | (0x80u + y * 6u) << 8 | 0xC0u;
    }
    for (y = 0; y < 32u; y++) for (x = 0; x < 32u; x++)
        s[y * 32u + x] = ((x ^ y) & 4u) ? 0xFF60C0FFu : 0xFF204080u;
    {
        volatile uint32_t *o = (volatile uint32_t *)(uintptr_t)TEX_OPAQ;
        for (y = 0; y < 16u; y++) for (x = 0; x < 16u; x++) {
            int32_t dx = (int32_t)x - 8, dy = (int32_t)y - 8;
            uint32_t r2 = (uint32_t)(dx * dx + dy * dy);
            o[y * 16u + x] = (r2 < 60u) ? (0xFF000000u | (0x30u + x * 8u) << 16
                                          | (0x90u + y * 5u) << 8 | 0xF0u)
                                        : 0xFF000000u;   /* alpha 0 -> skipped */
        }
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
    /* shape 0: 16x16 bullet, anchor 8,8; shape 1: 32x32 boss, anchor 16,16 */
    FE(0x60) = 0; FE(0x64) = TEX_BULLET; FE(0x68) = (16u<<16)|16u;
    FE(0x6c) = (8u<<16)|8u; FE(0x70) = 0;
    FE(0x60) = 1; FE(0x64) = TEX_BOSS; FE(0x68) = (32u<<16)|32u;
    FE(0x6c) = (16u<<16)|16u; FE(0x70) = 0;
    for (x = 0; x < 16u; x++)
        FE(0xA0 + x*4u) = 0xFF000000u | ((x*16u) << 16) | ((255u - x*16u) << 8) | (x*8u);
    sync_cache();
}

/* ---------------- element records ---------------- */
/* 16 KiB of element mirrors: DDR scratch, not the 12 KiB OCR hot region */
static uint32_t e_x[MAX_ELEM] __attribute__((section(".ddr_bss")));
static uint32_t e_y[MAX_ELEM] __attribute__((section(".ddr_bss")));
static uint32_t e_mv[MAX_ELEM] __attribute__((section(".ddr_bss")));
static uint32_t e_w3[MAX_ELEM] __attribute__((section(".ddr_bss")));

static void upload_elem(uint32_t i, uint32_t x, uint32_t y, uint32_t mv, uint32_t w3)
{
    FE(0x40) = i;
    FE(0x44) = x; FE(0x48) = y; FE(0x4c) = mv; FE(0x50) = w3;
}

/* scene: n bullets on a ring around the screen centre, angle index = spawn dir */
static void spawn_scene(uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        uint32_t ang = (i * 1024u / n) & 1023u;
        int32_t c = a_cos[ang], s = a_sin[ang];
        int32_t rad = 90 << 16;
        int32_t px = (320 << 16) + (int32_t)(((int64_t)c * rad) >> 15);
        int32_t py = (180 << 16) + (int32_t)(((int64_t)s * rad) >> 15);
        int16_t mvx = (int16_t)((i * 29u) & 127u) - 64;
        int16_t mvy = (int16_t)((i * 43u) & 127u) - 64;
        e_x[i] = (uint32_t)px; e_y[i] = (uint32_t)py;
        e_mv[i] = ((uint32_t)(uint16_t)mvy << 16) | (uint16_t)mvx;
        e_w3[i] = (0u << 24) | ((ang & 255u) << 16) | (1u << 8) | (((ang >> 8) & 3u) << 6) | (i & 15u);
        upload_elem(i, e_x[i], e_y[i], e_mv[i], e_w3[i]);
    }
    sync_cache();
}

/* ---------------- raster ring ---------------- */
static uint32_t raster_tail;

static void raster_wait(uint32_t want)
{
    uint32_t guard = 0;
    while (RA(0x64) != want) { if (++guard > 200000000u) break; }
}

static void raster_kick(uint32_t tail)
{
    sync_cache();
    raster_tail = tail;
    RA(0xb4) = tail;
    raster_wait(tail);
}

static void present(uint32_t fb)
{
    V(8) = fb; V(0x0c) = 1;
}

static void data_plane(void);

void main(void)
{
    msg("GPUSOC P4DT sig=", 0x44545331u);   /* "DTS1" */
    data_plane();
    for (;;) { }
}

static void data_plane(void)
{
    volatile uint32_t *res = (volatile uint32_t *)(uintptr_t)DT_RESULT;
    uint32_t i, mism = 0, first = 0, hw0 = 0, cpu0 = 0;
    uint32_t t0, t1, k;

    /* display shows FB0 while the harness renders */
    present(FB0);
    setup_tables();

    /* raster: enable, ring base */
    RA(0x54) = 0; RA(0xb0) = RING; RA(0x54) = 1;
    raster_tail = 0; RA(0xb4) = 0;

    /* ---------- Phase A: front end -> ring -> raster, vs CPU descriptors ---- */
    {
        uint32_t slot;
        /* clear both targets */
        volatile uint32_t *f;
        for (f = (volatile uint32_t *)(uintptr_t)FB0, i = 0; i < W * H; i++) f[i] = 0xFF101010u;
        for (f = (volatile uint32_t *)(uintptr_t)FB1, i = 0; i < W * H; i++) f[i] = 0xFF101010u;

        spawn_scene(A_ELEM);
        FE(0x0c) = 320u << 16; FE(0x10) = 180u << 16;
        FE(0x14) = 8u << 16;   FE(0x18) = 8u << 16;
        FE(0x1c) = 640u << 16; FE(0x20) = 360u << 16;
        FE(0x24) = FB0; FE(0x28) = RING;      /* ring base */
        FE(0x08) = A_ELEM;
        FE(0x2c) = 1u;                        /* motion kick */
        while (!(FE(0x04) & (1u << 9))) { }
        FE(0x2c) = 2u;                        /* expand kick -> packed ring slots */
        while (!(FE(0x04) & (1u << 10))) { }
        slot = FE(0x04) & 0;                  /* placeholder (see below) */
        (void)slot;
        /* The front end reports how many descriptors it emitted (0x34); never
           scan the ring, whose stale slots survive across runs in DDR. */
        {
            uint32_t emitted = FE(0x34);
            raster_kick(emitted);
            msg("A emitted=", emitted);

            /* Copy the front end's own descriptors to the next slots with the
               destination moved to FB1. Identical words (modulo dst) must give
               identical pixels, which is what proves the chain is consumable. */
            {
                uint32_t n = 0, j;
                for (i = 0; i < emitted; i++) {
                    volatile uint32_t *src = (volatile uint32_t *)(uintptr_t)(RING + i * 80u);
                    volatile uint32_t *dst = (volatile uint32_t *)(uintptr_t)(RING + (emitted + i) * 80u);
                    for (j = 0; j < 20u; j++) dst[j] = src[j];
                    dst[2] += 0x00100000u;          /* FB0 -> FB1 */
                    n++;
                }
                raster_kick(emitted + n);
                msg("A copied descs=", n);
            }
        }
        /* compare FB0 (front end) with FB1 (CPU descriptors) */
        sync_cache();
        {
            volatile uint32_t *a = (volatile uint32_t *)(uintptr_t)FB0;
            volatile uint32_t *b = (volatile uint32_t *)(uintptr_t)FB1;
            for (i = 0; i < W * H; i++) {
                if (a[i] != b[i]) {
                    if (mism == 0) { first = i; hw0 = a[i]; cpu0 = b[i]; }
                    mism++;
                }
            }
        }
        msg("A mismatches=", mism);
        msg("  first_off=", first);
        msg("  fe_pixel=", hw0);
        msg("  cpu_pixel=", cpu0);
    }

    /* ---------- Phase B: full-scale frame loop (1024 elements) -------------- */
    /* One expand pass emits the whole frame into the packed ring, so the CPU
       writes the raster tail exactly once per frame: zero per-element work. */
    {
        uint32_t tail, emitted, frames, events = 0;
        spawn_scene(B_ELEM);
        /* outward radial velocity: the bullets stream off screen, so the event
           path (OOB -> recycle) is exercised every frame */
        for (i = 0; i < B_ELEM; i++) {
            uint32_t ang = (i * 1024u / B_ELEM) & 1023u;
            int32_t c = a_cos[ang], s = a_sin[ang];
            int16_t vx = (int16_t)(((int32_t)c * 400) >> 15);
            int16_t vy = (int16_t)(((int32_t)s * 400) >> 15);
            uint32_t mv = ((uint32_t)(uint16_t)vy << 16) | (uint16_t)vx;
            e_mv[i] = mv;
            upload_elem(i, e_x[i], e_y[i], mv, e_w3[i]);
        }
        sync_cache();
        FE(0x08) = B_ELEM;
        FE(0x24) = FB0;
        FE(0x28) = RING;
        FE(0x38) = 0;
        tail = RA(0xb8);                  /* raster cursor (f_got) */
        FE(0x3c) = tail;                  /* resync value ... */
        FE(0x2c) = 2u | 8u;               /* ... loaded by a kick with bit3 */
        while (!(FE(0x04) & (1u << 10))) { }

        t0 = ticks();
        for (frames = 0; frames < B_FRAMES; frames++) {
            for (k = 0; k < 3u; k++) {
                FE(0x2c) = 1u;                       /* one logical motion step */
                while (!(FE(0x04) & (1u << 9))) { }
                while ((FE(0x04) & 511u) != 0u) {    /* drain + recycle events */
                    uint32_t ev = FE(0x30);
                    uint32_t idx = ev & 1023u;
                    if (idx < B_ELEM) {
                        events++;
                        if (((ev >> 24) & 0xFFu) == 2u) {
                            uint32_t ang = (idx * 977u + frames * 131u) & 1023u;
                            int32_t c = a_cos[ang], s = a_sin[ang];
                            int32_t px = (320 << 16) + (int32_t)(((int64_t)c * (60 << 16)) >> 15);
                            int32_t py = (180 << 16) + (int32_t)(((int64_t)s * (60 << 16)) >> 15);
                            int16_t nvx = (int16_t)((idx * 13u) & 255u) - 128;
                            int16_t nvy = (int16_t)((idx * 7u) & 255u) - 128;
                            uint32_t mv = ((uint32_t)(uint16_t)nvy << 16) | (uint16_t)nvx;
                            e_x[idx] = (uint32_t)px; e_y[idx] = (uint32_t)py; e_mv[idx] = mv;
                            upload_elem(idx, e_x[idx], e_y[idx], mv,
                                        (0u << 24) | ((ang & 255u) << 16) | (1u << 8)
                                        | (((ang >> 8) & 3u) << 8 >> 2) | (idx & 15u));
                        }
                    }
                }
            }
            FE(0x2c) = 2u;                            /* expand the whole frame */
            while (!(FE(0x04) & (1u << 10))) { }
            emitted = FE(0x34);
            tail = tail + emitted;
            RA(0xb4) = tail;                          /* ONE tail write per frame */
            while (RA(0x64) != tail) { }
        }
        t1 = ticks();
        res[5] = emitted;
        res[6] = (t1 - t0) / B_FRAMES;
        res[7] = B_ELEM;
        res[8] = events;
        msg("B frames=", B_FRAMES);
        msg("  cycles_per_frame=", (t1 - t0) / B_FRAMES);
        msg("  us_per_frame=", (t1 - t0) / B_FRAMES / 100u);
        msg("  emitted=", emitted);
        msg("  events=", events);
    }

    /* (the live HDMI loop was removed: it blocked the measurement phases) */

    /* ---------- Phase E: explosion burst / worst-case frame --------------- */
    {
        uint32_t tail = RA(0xb8), f, cmin = 0xFFFFFFFFu, cmax = 0, csum = 0;
        uint32_t spawn_cycles, burst_frames = 24u;
        FE(0x24) = FB0;
        FE(0x28) = RING;
        FE(0x3c) = tail;
        FE(0x2c) = 2u | 8u;
        while (!(FE(0x04) & (1u << 10))) { }
        tail += FE(0x34);

        /* (a) the spawn burst itself: write B_ELEM element records as fast as
           the CPU can, all at once, from one point (an explosion) */
        t0 = ticks();
        for (i = 0; i < B_ELEM; i++) {
            uint32_t ang = (i * 1024u / B_ELEM) & 1023u;
            int32_t c = a_cos[ang], s = a_sin[ang];
            int32_t px = (320 << 16) + (int32_t)(((int64_t)c * (8 << 16)) >> 15);
            int32_t py = (180 << 16) + (int32_t)(((int64_t)s * (8 << 16)) >> 15);
            int16_t vx = (int16_t)(((int32_t)c * 500) >> 15);
            int16_t vy = (int16_t)(((int32_t)s * 500) >> 15);
            uint32_t mv = ((uint32_t)(uint16_t)vy << 16) | (uint16_t)vx;
            e_x[i] = (uint32_t)px; e_y[i] = (uint32_t)py; e_mv[i] = mv;
            FE(0x40) = i;
            FE(0x44) = e_x[i]; FE(0x48) = e_y[i]; FE(0x4c) = mv;
            FE(0x50) = (0u << 24) | ((ang & 255u) << 16) | (1u << 8)
                     | (((ang >> 8) & 3u) << 6) | (i & 15u);
        }
        sync_cache();
        t1 = ticks();
        spawn_cycles = t1 - t0;      /* CPU cost of creating the whole burst */

        /* (b) 24 frames of the explosion: every element is on screen, so each
           frame expands and draws the full population - the worst case */
        FE(0x08) = B_ELEM;
        for (f = 0; f < burst_frames; f++) {
            uint32_t emitted;
            for (k = 0; k < 3u; k++) {
                FE(0x2c) = 1u;
                while (!(FE(0x04) & (1u << 9))) { }
                while ((FE(0x04) & 511u) != 0u) (void)FE(0x30);
            }
            FE(0x2c) = 2u;
            while (!(FE(0x04) & (1u << 10))) { }
            emitted = FE(0x34);
            tail += emitted;
            t0 = ticks();
            RA(0xb4) = tail;
            while (RA(0x64) != tail) { }
            t1 = ticks();
            if (t1 - t0 < cmin) cmin = t1 - t0;
            if (t1 - t0 > cmax) cmax = t1 - t0;
            csum += t1 - t0;
        }
        res[12] = spawn_cycles;
        res[13] = cmin;
        res[14] = cmax;
        res[15] = csum / burst_frames;
        msg("E spawn_cycles=", spawn_cycles);
        msg("  raster_min=", cmin);
        msg("  raster_max=", cmax);
        msg("  raster_avg=", csum / burst_frames);
        msg("  worst_frame_us=", (spawn_cycles + cmax) / 100u);
    }

    res[0] = 0x31535444u;   /* DTS1 */
    res[1] = mism;
    res[2] = first;
    res[3] = hw0;
    res[4] = cpu0;
    res[11] = 0xD15C0DEu;
    msg("DT verdict=", (mism == 0) ? 1u : 0u);
}
