/* max_csr.h — 自定义指令 / 等待原语契约（板端 CSR 或 .insn） */
#ifndef ST_MAX_CSR_H
#define ST_MAX_CSR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* FLUSH_LINE: 写回并无效包含 addr 的一条 D$。整 cache 0x500f 的行粒度版。 */
void max_flush_line(volatile void* addr);

/* DOT2X16: r = (int32)a0*b0 + (int32)a1*b1，饱和不需要。 */
int32_t max_dot2x16(int32_t a0, int32_t a1, int32_t b0, int32_t b1);

/* DEG: 与 getDeg 同象限/tantbl 语义，DIV=1024。 */
int max_deg(int x, int y);

/* IRQ 等待：直到 predicate 非 0；板端 WFI/自旋+中断，宿主自旋。 */
uint32_t max_wait_irq(uint32_t (*pred)(void*), void* user, uint32_t timeout);

#ifdef __cplusplus
}
#endif
#endif
