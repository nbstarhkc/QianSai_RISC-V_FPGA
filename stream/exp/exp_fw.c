// exp_fw.c — self-contained OCR-resident latency-probe firmware (exp branch).
// Code/data/stack all live in OCR (on-chip SRAM); the CPU never depends on
// DDR. DDR is only touched by the explicit measurement loads below and by
// probe_gen's traffic masters.
//
// UART output uses the SoC's system UART directly (no hw.c dependency).
#include <stdint.h>

#define UART_CTRL 0xF8010000u
#define UART_TX   (*(volatile uint8_t  *)(UART_CTRL + 0x0u))
#define UART_STAT (*(volatile uint32_t *)(UART_CTRL + 0x4u))
#define CLINT_TIME (*(volatile uint32_t *)(0xF8B00000u + 0xbff8u))
#define PER1(a) (*(volatile uint32_t *)(0xF8100200u + (a)))
#define QMT(a)  (*(volatile uint32_t *)(0xF8100500u + (a)))
#define KVEC(a) (*(volatile uint32_t *)(0xF8100300u + (a)))

static void putc_(char c) {
 while(((UART_STAT >> 16) & 255u) == 0) {}
 UART_TX = (uint8_t)c;
}
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void puthex(uint32_t v) {
 for(int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]);
}
static uint32_t tick(void) { return CLINT_TIME; }

static uint32_t median_of(uint32_t *v, unsigned n) {
 for(unsigned i = 1; i < n; i++) {
  uint32_t k = v[i]; unsigned j = i;
  while(j && v[j-1] > k) { v[j] = v[j-1]; j--; }
  v[j] = k;
 }
 return v[n >> 1];
}

static uint32_t tick_overhead(void) {
 uint32_t m = 0xFFFFFFFFu;
 for(unsigned i = 0; i < 64; i++) {
  uint32_t a = tick(); uint32_t b = tick();
  if(b - a < m) m = b - a;
 }
 return m;
}

#define LAT_OF(expr) ({ uint32_t a_ = tick(); volatile uint32_t v_ = (expr); (void)v_; tick() - a_; })

static void sweep(const char *tag, uint32_t base, unsigned stride, unsigned count) {
 uint32_t v[64];
 uint32_t ovl = tick_overhead();
 for(unsigned i = 0; i < count; i++) v[i] = LAT_OF(*(volatile uint32_t *)(base + i * stride));
 uint32_t mn = 0xFFFFFFFFu;
 for(unsigned i = 0; i < count; i++) if(v[i] < mn) mn = v[i];
 puts_("[LAT] "); puts_(tag);
 puts_(" min="); puthex(mn - ovl);
 puts_(" med="); puthex(median_of(v, count) - ovl);
 puts_(" raw_med="); puthex(median_of(v, count));
 puts_(" ovl="); puthex(ovl);
 puts_("\r\n");
}

static void qmath_lat(void) {
 uint32_t v[32];
 uint32_t ovl = tick_overhead();
 for(unsigned i = 0; i < 32; i++) {
  uint32_t a = tick();
  QMT(0x08u) = 0x00000000u; QMT(0x0cu) = 0x00010000u;
  QMT(0x10u) = 0x00000000u; QMT(0x14u) = 0x00010000u;
  QMT(0x04u) = 0x00000001u;  /* MUL, combinational */
  volatile uint32_t r0 = QMT(0x1cu); (void)r0;
  v[i] = tick() - a;
 }
 puts_("[LAT] qmath_mul med="); puthex(median_of(v, 32) - ovl);
 puts_(" raw_med="); puthex(median_of(v, 32)); puts_("\r\n");
 for(unsigned i = 0; i < 32; i++) {
  uint32_t a = tick();
  QMT(0x08u) = 0x00000000u; QMT(0x0cu) = 0x00010000u;
  QMT(0x10u) = 0x00000000u; QMT(0x14u) = 0x00008000u;
  QMT(0x04u) = 0x00000002u;  /* DIV, 127-step iterative */
  while(QMT(0x18u) & 1u) {}
  volatile uint32_t r0 = QMT(0x1cu); (void)r0;
  v[i] = tick() - a;
 }
 puts_("[LAT] qmath_div med="); puthex(median_of(v, 32) - ovl);
 puts_(" raw_med="); puthex(median_of(v, 32)); puts_("\r\n");
}

static void kvec_lat(void) {
 uint32_t v[32];
 uint32_t ovl = tick_overhead();
 if(KVEC(0) != 0x56454331u) { puts_("[LAT] kvec signature missing\r\n"); return; }
 for(unsigned i = 0; i < 32; i++) {
  uint32_t a = tick();
  KVEC(4) = (3u << 16) | 4u;
  KVEC(0x0cu) = 0x0100u;
  volatile uint32_t r0 = KVEC(0x14u); (void)r0;
  v[i] = tick() - a;
 }
 puts_("[LAT] kvec med="); puthex(median_of(v, 32) - ovl);
 puts_(" raw_med="); puthex(median_of(v, 32)); puts_("\r\n");
}

void main(void) {
 *(volatile uint32_t *)0xF8100008u = 54u;   /* UART divider: works even if the boot never ran */
 *(volatile uint32_t *)0xF810000cu = 7u;
 puts_("[EXP] OCR latency firmware up\r\n");
 sweep("cpu_apb",      0xF8100200u, 4u,      64);
 sweep("cpu_ocr",      0xF9002000u, 0x400u,  23); /* OCR 32K: 0x2000+22*0x400=0x7800 边界内 */
 sweep("cpu_ddr_hit",  0x00900000u, 0x400u,  64);
 sweep("cpu_ddr_miss", 0x00800000u, 0x1000u, 64);
 sweep("cpu_ddr_far",  0x02000000u, 0x1000u, 64);
 { /* D-cache hit: re-read one warm line 64 times (first touch warms it) */
  static volatile uint32_t *warm = (volatile uint32_t *)0x01000000u;
  uint32_t v2[64]; uint32_t ovl2 = tick_overhead();
  warm[0] = 1u;
  for(unsigned i = 0; i < 64; i++) { uint32_t a = tick(); volatile uint32_t r = warm[0]; (void)r; v2[i] = tick() - a; }
  puts_("[LAT] cpu_cache_hit min="); puthex(median_of(v2, 64) - ovl2);
  puts_(" med="); puthex(median_of(v2, 64) - ovl2);
  puts_(" raw_med="); puthex(median_of(v2, 64)); puts_("\r\n");
 }
 qmath_lat();
 kvec_lat();
 puts_("[EXP] CPU-side done; probe_gen running, PER1 0x94/98/9C via JTAG\r\n");
 for(;;) {}
}
