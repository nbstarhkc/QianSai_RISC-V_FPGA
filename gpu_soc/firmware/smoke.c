/* gpu_soc P1 smoke firmware.
 *
 * Proves the P1 skeleton end to end:
 *   1. UART works (signature + progress)
 *   2. DDR3 works (pattern write / read-back self-test)
 *   3. scanout works (solid framebuffer presented over HDMI)
 *
 * No game logic, no engine, no coprocessors -- P2/P3 add those.
 */
#include <stdint.h>
#include "memory.h"
#include "soc.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define U(o)   REG(SYSTEM_UART_0_IO_CTRL + (o))
#define V(o)   REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))

#define FB0        0x00100000u   /* framebuffer 0 */
#define DDR_TEST   0x00400000u   /* scratch, away from the framebuffer */

#define SCR_W      640u
#define SCR_H      360u

static void tx(char c) { while (!((U(4) >> 16) & 255u)) { } U(0) = (uint8_t)c; }

static void msg(const char *p, uint32_t v)
{
    while (*p) tx(*p++);
    for (int n = 28; n >= 0; n -= 4) tx("0123456789abcdef"[(v >> n) & 15u]);
    tx('\r'); tx('\n');
}

void main(void)
{
    msg("GPUSOC P1 sig=", 0x47505531u);          /* "GPU1" */
    msg("  ddr_test_at=", DDR_TEST);
    msg("  fb0=", FB0);

    /* ---- DDR3 pattern self-test ---- */
    {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)DDR_TEST;
        uint32_t bad = 0, i;
        for (i = 0; i < 16384u; i++) p[i] = 0xA5A50000u + i;
        for (i = 0; i < 16384u; i++) if (p[i] != 0xA5A50000u + i) bad++;
        msg("DDR bad=", bad);
    }

    /* ---- scanout: solid framebuffer ---- */
    {
        volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)FB0;
        uint32_t i;
        for (i = 0; i < SCR_W * SCR_H; i++) fb[i] = 0xFF2060A0u;
        V(8) = FB0;      /* present target */
        V(0x0c) = 1;     /* kick */
        msg("FB presented; expect solid blue", 0);
        msg("scanout_front=", V(0x10));
    }

    for (;;) { }
}
