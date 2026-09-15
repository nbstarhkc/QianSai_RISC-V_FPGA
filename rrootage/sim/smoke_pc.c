/* smoke_pc.c — 在 PC 上跑板端那套固件（blit2.c + smoke_main.c），接到引擎模型上。
 *
 * 目的：烧板之前先把"驱动 -> 描述符 -> 门铃 -> 引擎执行 -> framebuffer -> present"
 * 这条链在 PC 上验证掉。同一份 blit2.c / smoke_main.c 原样编译，只换 HAL 实现：
 *   板端：MMIO 读写；这里：blit2_sim.c 的寄存器模型 + DDR 字节数组。
 *
 * 用法：smoke_pc <out.ppm>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>

#include "blit2.h"
/* blit2.h（板端驱动，寄存器用宏）与 blit2_sim.h（引擎模型，寄存器用枚举）重名。
 * 取值一致（BL2_CONTROL=0x08、FB0_BASE=0x100000…），这里让枚举那套生效即可。 */
#undef BL2_ID
#undef BL2_STATUS
#undef BL2_CONTROL
#undef BL2_OP
#undef BL2_SRC
#undef BL2_DST
#undef BL2_W
#undef BL2_H
#undef BL2_SS
#undef BL2_DS
#undef BL2_COLOR
#undef BL2_CYCLES
#undef BL2_PIXELS
#undef BL2_ERRCODE
#undef BL2_R_KEY
#undef BL2_ALPHA
#undef BL2_M00
#undef BL2_M01
#undef BL2_M10
#undef BL2_M11
#undef BL2_U0
#undef BL2_V0
#undef BL2_SW
#undef BL2_SH
#undef BL2_AFOP
#undef BL2_DESC_BASE
#undef BL2_DESC_COUNT
#undef BL2_DESC_DONE
#undef BL2_DESC_IDX
#undef BL2_SOLID
#undef BL2_COPY
#undef BL2_OPKEY
#undef BL2_BLEND
#undef BL2_ADD
#undef BL2_MOD
#undef BL2_AFFINE
#undef AF_BLEND
#undef AF_ADD
#undef AF_MOD
#undef FB0_BASE
#undef FB1_BASE
#undef FB_W
#undef FB_H
#undef FB_STRIDE
#undef BL2_DESC_WORDS
#undef BL2_DESC_BYTES
#include "blit2_sim.h"

static uint32_t g_fb_base = FB0_BASE;
static int g_presents = 0;
static uint32_t g_ticks = 0;
static jmp_buf g_done;

/* ---- HAL：板端 MMIO -> 引擎模型 ---- */
void blit2_hal_write(uint32_t addr, uint32_t val)
{
    if (addr >= BLIT2_APB_BASE && addr < BLIT2_APB_BASE + 0x80u) {
        uint16_t off = (uint16_t)(addr - BLIT2_APB_BASE);
        blit2_reg_write(off, val);
        if (off == BL2_CONTROL) {
            if (val & 1u) blit2_exec();          /* bit0 start：单发执行 */
            if (val & 4u) blit2_queue_run();     /* bit2 queue_go：门铃 -> 取指执行整批 */
        }
        return;
    }
    if (addr >= SCANOUT_APB_BASE && addr < SCANOUT_APB_BASE + 0x40u) {
        uint16_t off = (uint16_t)(addr - SCANOUT_APB_BASE);
        if (off == SC_BASE) g_fb_base = val;
        else if (off == SC_CONTROL && (val & 1u)) {
            g_presents++;
            if (g_presents >= 2) longjmp(g_done, 1);   /* 烟测：present 两次就收工 */
        }
        return;
    }
}

uint32_t blit2_hal_read(uint32_t addr)
{
    if (addr >= BLIT2_APB_BASE && addr < BLIT2_APB_BASE + 0x80u)
        return blit2_reg_read((uint16_t)(addr - BLIT2_APB_BASE));
    if (addr >= SCANOUT_APB_BASE && addr < SCANOUT_APB_BASE + 0x40u) {
        uint16_t off = (uint16_t)(addr - SCANOUT_APB_BASE);
        if (off == SC_ID) return 0x56494431u;               /* 'VID1' */
        if (off == SC_STATUS) return 1u;                    /* enabled，pending 已落 */
        return 0;
    }
    return 0;
}

void blit2_hal_barrier(void) { }
uint32_t blit2_hal_tick(void) { return ++g_ticks; }
uint8_t* blit2_hal_ddr_ptr(uint32_t addr) { return blit2_ddr() + (addr - DDR_BASE); }

extern int smoke_app_main(int argc);   /* smoke_main.c 的入口（PC 构建时改名） */

static void dump_ppm(const char* path, uint32_t fb)
{
    const uint8_t* p = blit2_hal_ddr_ptr(fb);
    FILE* f = fopen(path, "wb");
    int y, x;
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", FB_W, FB_H);
    for (y = 0; y < FB_H; y++)
        for (x = 0; x < FB_W; x++) {
            const uint8_t* q = p + (size_t)y * FB_STRIDE + (size_t)x * 4;
            uint8_t rgb[3] = { q[2], q[1], q[0] };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

int main(int argc, char** argv)
{
    const char* out = argc > 1 ? argv[1] : "smoke_pc.ppm";
    int rc;

    blit2_init();
    if (blit2_selftest() != 0) { printf("engine selftest FAILED\n"); return 1; }
    /* 描述符/素材区由 smoke_main.c 自己选（与板端一致的地址） */
    blit2.desc_base = 0;                  /* 由 blit2_init(0x360000) 覆盖 */

    if (setjmp(g_done) == 0) {
        rc = smoke_app_main(1);
        printf("smoke main returned %d（预期它一直在 present 循环里）\n", rc);
    }
    printf("presents=%d  desc executed=%llu  rect=%llu px  affine=%llu px  written=%llu px\n",
           g_presents,
           (unsigned long long)blit2.desc_exec,
           (unsigned long long)blit2.px_rect,
           (unsigned long long)blit2.px_affine,
           (unsigned long long)blit2.px_written);
    printf("ops used: solid=%llu copy=%llu key=%llu blend=%llu add=%llu mod=%llu\n",
           (unsigned long long)blit2.ops_used[1], (unsigned long long)blit2.ops_used[2],
           (unsigned long long)blit2.ops_used[3], (unsigned long long)blit2.ops_used[4],
           (unsigned long long)blit2.ops_used[5], (unsigned long long)blit2.ops_used[6]);
    printf("last error=%u\n", blit2.last_error);
    dump_ppm(out, g_fb_base);
    printf("saved %s\n", out);
    return 0;
}
