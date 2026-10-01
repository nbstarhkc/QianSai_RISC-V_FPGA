/* gpu_soc sprite-path microbenchmark: what does one sprite cost on the CPU?
 *
 * The ported games submit every sprite/text/effect through the Kit's
 * transformed() -> affine_make_cropped() -> blit_affine() path, which builds a
 * 20-word descriptor in the CPU and pushes it into the DDR ring. The unified
 * SoC adds a second way: the CPU writes a 16 B element record and the GPU front
 * end integrates + expands it in hardware.
 *
 * This measures, on the board with wall-clock ticks:
 *   A) Kit path  : affine_make_cropped + blit_affine per sprite (status quo)
 *   B) element   : CPU cost of writing the 4-word element record per sprite
 *   C) front end : hardware cost of one motion step + one expand over the same
 *                  population (already characterised, re-measured here for the
 *                  same sprite count so the comparison is apples to apples)
 *
 * Results at ST_RESULT (0x00F00300): {'STS1', a_cycles, b_cycles, c_cycles,
 *   n_sprite, a_per_sprite, b_per_sprite, c_per_sprite}
 */
#include <stdint.h>
#include "game.h"

#define ST_RESULT   0x00F00300u
#define RING        0x00E00000u
#define N_SPRITE    512u
#define FE(o)       REG(IO_APB_SLAVE_0_INPUT + 0x800u + (o))
#define RA(o)       REG(IO_APB_SLAVE_0_INPUT + (o))
#define FE_PAL(i)   REG(IO_APB_SLAVE_0_INPUT + 0x900u + (i) * 4u)   /* 4 B aligned */

extern const uint32_t kit_atlas[];
extern void blit_queue_init(void);
/* globals the Kit's render.c expects from the application entry */
uint32_t work_peak, trail_ticks;

static void sync_cache_(void)
{
    __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}

void main(void)
{
    volatile uint32_t *res = (volatile uint32_t *)(uintptr_t)ST_RESULT;
    uint32_t i, t0, t1, a_cyc, b_cyc, c_cyc;
    Affine a;

    puts_("\r\n== SPRITE PATH BENCH ==\r\n");
    M(0) = 0x57535000u;                 /* "WSP" marker: bench started */

    blit_queue_init();                  /* enable the engine, ring base, ring_on */
    /* a 16x16 sprite out of the Kit atlas, drawn at a spread of positions */
    uint32_t src = (uint32_t)(uintptr_t)(kit_atlas + 64u);

    /* ---- A: the Kit's own submission path ---- */
    t0 = tick();
    for (i = 0; i < N_SPRITE; i++) {
        uint32_t ang = (i * 37u) & 255u;
        if (!affine_make_cropped(&a, 16, 16,
                                 (int32_t)(40u + (i % 32u) * 18u),
                                 (int32_t)(40u + (i / 32u) * 18u),
                                 16, 16, ang, 0, 0, 0)) continue;
        blit_affine(src, FB0, &a, 0xFFFFFFFFu, 0);
    }
    blit_fence();
    t1 = tick();
    a_cyc = t1 - t0;

    /* ---- B: CPU cost of the element-record path for the same population ---- */
    FE(0x08) = N_SPRITE;
    FE(0x0c) = 320u << 16; FE(0x10) = 180u << 16;
    FE(0x14) = 8u << 16;   FE(0x18) = 8u << 16;
    FE(0x1c) = 640u << 16; FE(0x20) = 360u << 16;
    FE(0x24) = FB0;
    FE(0x28) = 0x00E80000u;   /* scratch DDR: the expand pass writes 40 KiB here */
    /* shape 0 = a 16x16 sprite out of the Kit atlas (the front end needs a
       shape entry or every element is rejected as zero-sized) */
    FE(0x60) = 0; FE(0x64) = (uint32_t)(uintptr_t)(kit_atlas + 64u);
    FE(0x68) = (16u << 16) | 16u; FE(0x6c) = (8u << 16) | 8u; FE(0x70) = 0;
    for (i = 0; i < 256u; i++) FE_PAL(i) = 0xFF000000u | (i * 0x010101u);
    sync_cache_();
    t0 = tick();
    for (i = 0; i < N_SPRITE; i++) {
        uint32_t ang = (i * 37u) & 255u;
        FE(0x40) = i;
        FE(0x44) = (uint32_t)((40u + (i % 32u) * 18u) << 16);
        FE(0x48) = (uint32_t)((40u + (i / 32u) * 18u) << 16);
        FE(0x4c) = ((uint32_t)(uint16_t)((i * 7u) & 255u) << 16)
                 | (uint16_t)((i * 11u) & 255u);
        FE(0x50) = (0u << 24) | ((ang & 255u) << 16) | (1u << 8)
                 | (((ang >> 8) & 3u) << 6) | (i & 15u);
    }
    sync_cache_();
    t1 = tick();
    b_cyc = t1 - t0;

    /* ---- C: hardware motion + expand over the same population ---- */
    FE(0x2c) = 1u;
    while (!(FE(0x04) & (1u << 9))) { }
    FE(0x2c) = 2u;
    t0 = tick();
    while (!(FE(0x04) & (1u << 10))) { }
    t1 = tick();
    c_cyc = t1 - t0;

    report("A kit_path_cycles=", a_cyc);
    report("  A per_sprite=", a_cyc / N_SPRITE);
    report("B element_cpu_cycles=", b_cyc);
    report("  B per_sprite=", b_cyc / N_SPRITE);
    report("C frontend_cycles=", c_cyc);
    report("  C per_sprite=", c_cyc / N_SPRITE);

    /* ---- D: raster cost per engine flag set (the front end bakes the flags
       into every descriptor, so each variant needs a fresh expand) ---- */
    {
        static const uint32_t fl[6] = { 0u, 1u<<12, 1u<<13, (1u<<12)|(1u<<13),
                                        1u<<11, (1u<<11)|(1u<<12)|(1u<<13) };
        uint32_t tail = RA(0xb8), v, e, t2;
        /* blit_queue_init pointed the fetcher at the Kit's own ring_buf; move it
           to the same DDR area the front end will write into */
        RA(0xb0) = RING;
        FE(0x28) = RING;                     /* descriptors land in the raster ring */
        for (v = 0; v < 6u; v++) {
            FE(0x38) = fl[v];
            FE(0x3c) = tail;
            FE(0x2c) = 2u | 8u;              /* expand + load the ring base */
            while (!(FE(0x04) & (1u << 10))) { }
            e = FE(0x34);
            tail += e;
            t0 = tick();
            RA(0xb4) = tail;
            while (RA(0x64) != tail) { }
            t2 = tick();
            res[8 + v] = t2 - t0;
            report("D flags=", fl[v]);
            report("  raster_cycles=", t2 - t0);
            report("  emitted=", e);
        }
        FE(0x38) = 0;
    }

    res[0] = 0x31535453u;   /* STS1 */
    res[1] = a_cyc;
    res[2] = b_cyc;
    res[3] = c_cyc;
    res[4] = N_SPRITE;
    res[5] = a_cyc / N_SPRITE;
    res[6] = b_cyc / N_SPRITE;
    res[7] = c_cyc / N_SPRITE;
    for (;;) { }
}
