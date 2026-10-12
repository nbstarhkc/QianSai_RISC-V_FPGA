#include "max_csr.h"
#include <string.h>

#ifndef MAX_BOARD
/* 宿主：语义桩 — 行 flush/IRQ 用自旋模拟；板端换 CSR/WFI。 */

void max_flush_line(volatile void* addr)
{
    (void)addr;
    /* 无操作：宿主无 D$ 行状态；板端 asm volatile(".insn ...") */
}

int32_t max_dot2x16(int32_t a0, int32_t a1, int32_t b0, int32_t b1)
{
    return (int32_t)((int64_t)a0 * b0 + (int64_t)a1 * b1);
}

int max_deg(int x, int y); /* max_draw.c */

uint32_t max_wait_irq(uint32_t (*pred)(void*), void* user, uint32_t timeout)
{
    uint32_t n = 0;
    while (n < timeout) {
        if (pred && pred(user)) return n;
        n++;
    }
    return n;
}
#endif
