/* blit2_hal_rv.c — 板端 HAL：真 MMIO 读写 + CLINT mtime 计时。
 * 与 sim/smoke_pc.c 的 HAL 是同一组接口的两个实现，blit2.c / smoke_main.c 原样共用。
 */
#include "blit2.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define CLINT_MTIME (SYSTEM_CLINT_CTRL + 0xbff8u)

/* 只用到这两个基址，直接写死，避免依赖 bsp 头（编译时靠 -D 覆盖即可） */
#ifndef SYSTEM_CLINT_CTRL
#define SYSTEM_CLINT_CTRL 0xf8b00000u
#endif

void blit2_hal_write(uint32_t addr, uint32_t val) { REG(addr) = val; }

uint32_t blit2_hal_read(uint32_t addr) { return REG(addr); }

void blit2_hal_barrier(void)
{
    /* Data DMA needs the Sapphire D-cache writeback/invalidate operation.
     * No executable code changes here: fence.i would evict hot instructions
     * on every frame. Keep memory barriers on both sides of the cache op. */
    __asm__ volatile("fence" ::: "memory");
    __asm__ volatile(".word 0x500F\nfence" ::: "memory");
}

uint32_t blit2_hal_tick(void) { return REG(CLINT_MTIME); }

uint8_t* blit2_hal_ddr_ptr(uint32_t addr) { return (uint8_t *)(uintptr_t)addr; }
