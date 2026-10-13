#ifndef GC_HOST_H
#define GC_HOST_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "../firmware/game.h"
#include "../game_center/firmware/gc_common.h"

static uint32_t host_gpio = ~0u, host_regs[512], host_time;
static const unsigned char *host_uart;
static size_t host_uart_left;
static uint32_t host_uart_read(unsigned off) {
  if (off == 4) return host_uart_left ? 1u << 24 : 0;
  assert(off == 0 && host_uart_left);
  host_uart_left--;
  return *host_uart++;
}
static volatile uint32_t *host_reg(uint32_t addr) {
  if (addr == SYSTEM_GPIO_0_IO_CTRL) return &host_gpio;
  if (addr == SYSTEM_CLINT_CTRL + 0xbff8u) return &host_time;
  if (addr >= IO_APB_SLAVE_0_INPUT && addr < IO_APB_SLAVE_0_INPUT + sizeof(host_regs))
    return &host_regs[(addr - IO_APB_SLAVE_0_INPUT) / 4];
  return (volatile uint32_t *)(uintptr_t)addr;
}
#undef REG
#define REG(addr) (*host_reg(addr))
#undef U
#define U(off) host_uart_read(off)

static unsigned host_commands;
static uint32_t host_front;
static void host_map(void) {
  void *p = mmap((void *)0x100000, 0x700000, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
  assert(p == (void *)0x100000);
}
uint32_t tick(void) { return ++host_time; }
void sync_cache(void) {}
void barrier(void) {}
void blit_fence(void) {}
void blit_batch_begin(void) {}
void blit_batch_end(void) {}
void frame_pipeline_finish(void) {}
void frame_pipeline_reset(void) {}
void frame_pipeline_stats_reset(void) {}
void present_wait(void) {}
uint32_t triple_buffer;
void fail(uint32_t code) { fprintf(stderr, "firmware fail %x\n", code); abort(); }
void puts_(const char *s) { (void)s; }
void hex(uint32_t v) { (void)v; }
void putc_(char c) { (void)c; }
void report(const char *s, uint32_t v) { (void)s; (void)v; }
uint32_t present(uint32_t fb) {
  assert(fb != host_front);
  host_front = fb;
  V(0x10) = fb;
  return fb == FB0 ? FB1 : FB0;
}
uint32_t frame_pipeline_submit(uint32_t fb) { return present(fb); }
void blit(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
          uint32_t ss, uint32_t ds, uint32_t color, uint32_t key, uint32_t flags) {
  assert(w && h && w <= 2048 && h <= 2048 && ds >= w * 4);
  assert(dst >= 0x100000 && (uint64_t)dst + (h - 1) * ds + w * 4 <= 0x800000);
  if (host_front) assert(dst + (h - 1) * ds + w * 4 <= host_front || dst >= host_front + H * STRIDE);
  if (op != OP_FILL) {
    assert(ss >= w * 4 && src >= 0x100000);
    assert((uint64_t)src + (h - 1) * ss + w * 4 <= 0x800000);
  }
  host_commands++;
  for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++) {
    uint32_t *d = (uint32_t *)(uintptr_t)(dst + y * ds + x * 4);
    uint32_t s = op == OP_FILL ? color : *(uint32_t *)(uintptr_t)(src + y * ss + x * 4);
    if ((flags & 1) && (s & 0xffffff) == (key & 0xffffff)) continue;
    if (op == OP_BLEND && !(s >> 24)) continue;
    assert(op != OP_BLEND || (s >> 24) == 255);
    *d = s;
  }
}
#ifndef GC_TEST_COMMON
static GcInput host_input;
GcInput gc_poll(void) { GcInput in = host_input; host_input.rise = 0; host_input.ch = 0; return in; }
void gc_reset_input(void) { memset(&host_input, 0, sizeof(host_input)); }
void gc_uart_report(const char *tag, const char *game) { (void)tag; (void)game; }
void gc_capture(uint32_t fb) { (void)fb; }
void gc_hold_for_capture(uint32_t fb) { (void)fb; }
#endif
#endif
