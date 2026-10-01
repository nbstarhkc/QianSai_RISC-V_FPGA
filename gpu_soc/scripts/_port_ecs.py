"""One-off port of the branch ECS game into the game-center tree.

The branch source is kept as the game-logic baseline.  This script only
rewrites the platform seam, the opcode/queue adapter and the launcher entry;
the map, entity, weapon and collision code below it is untouched.
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent.parent
p = ROOT / "game_center" / "firmware" / "game_ecs_branch.c"
s = p.read_text(encoding="utf-8")


def cut(text, start, end, replacement):
    a = text.index(start)
    b = text.index(end, a)
    return text[:a] + replacement + text[b:]


TOP = r'''#include "game.h"
#include "gc_common.h"
#include "ecs_sprites.h"
#include "ecs_tiles.h"
#include "vs_zh.h"

/* ---- game-center memory map -------------------------------------------------
   Main's RTL already keeps FB0/FB1/FB2 at 0x100000/0x200000/0x400000 and the
   Kit tile atlas at 0x300000.  The branch ECS map windows therefore move to
   the free 0x600000..0x800000 span below the application image.  The RTL DMA
   aperture is widened to 0x00800000 by this branch so COPY/BLEND can use them.
   The ECS tile and sprite atlases are copied into the same aperture at start. */
#define ECS_GC_DDR __attribute__((section(".gcram")))
#define ECS_MAX_ENEMY 220
#define ENEMY_CAP 120
#define ECS_MAX_SHOT 90
#define ECS_MAX_FX 10
#define WSTRIDE (W * 4u)
#define NFB 3
#define WORLD_W (MAP_W * TILE_PX)
#define WORLD_H (MAP_H * TILE_PX)
#define VIEW_W W
#define VIEW_H H
#define TILE_ASTRIDE (TILE_ATLAS_COLS * TILE_PX * 4u)

#define MAPWIN0 0x00600000u
#define MAPWIN1 0x006e1000u              /* 640x360x4 = 0xE1000 later */
#undef TILE_ATLAS_ADDR
#define TILE_ATLAS_ADDR 0x00520000u
#define ECS_ATLAS_ADDR  0x00560000u
#define ECS_FONT_ADDR   0x00590000u

extern const unsigned char _binary_ecs_atlas_bin_start[];
extern const unsigned char _binary_ecs_tiles_bin_start[];
extern const unsigned char _binary_ascii8_bin_start[];
#define ATLAS ECS_ATLAS_ADDR
#define FONT  ECS_FONT_ADDR
#define ECS_TILES TILE_ATLAS_ADDR

static inline int w2s(int32_t v) { return (int)v; }
'''

s = cut(s, "#include <stdint.h>", "// ---- the dagger's upgrade pool", TOP)

LOW = r'''/* Branch low-level code adapted to main's driver. */
static uint32_t ecs_ticks(void) { return tick(); }
static void ecs_barrier(void) { barrier(); }

static int ecs_exit, ecs_grab, ecs_hold;

/* Main's present() owns the ring/triple-buffer protocol. The ECS code used a
   non-blocking mailbox write; use the same mailbox but drain the engine first. */
static void ecs_present(uint32_t base) {
  blit_fence();
  present_wait();
  V(8) = base; ecs_barrier(); V(12) = 1;
}

static void cmd_ds(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                   uint32_t ss, uint32_t ds, uint32_t color, uint32_t key, uint32_t alpha) {
  (void)alpha;
  if (op == 1u)      blit(OP_FILL, 0u, dst, w, h, 4u, ds, color, 0u, 0u);
  else if (op == 2u) blit(OP_COPY, src, dst, w, h, ss, ds, 0u, key, 0u);
  else if (op == 3u) blit(OP_COPY, src, dst, w, h, ss, ds, 0u, key, 1u);
  else               blit(OP_BLEND, src, dst, w, h, ss, ds, color, key, 0u);
  g_cmds++;
}
static void cmd(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                uint32_t ss, uint32_t color, uint32_t key, uint32_t alpha) {
  cmd_ds(op, src, dst, w, h, ss, STRIDE, color, key, alpha);
}

/* The branch's op=5/6/7 batch engine is replaced by the same recorded display
   list submitted through main's DESC ring. This preserves command order while
   using the RTL that is already in the main branch. */
#define DL_MAX 1200
static uint32_t dl_src[DL_MAX] ECS_GC_DDR, dl_dst[DL_MAX] ECS_GC_DDR;
static uint32_t dl_w[DL_MAX] ECS_GC_DDR, dl_h[DL_MAX] ECS_GC_DDR;
static int dl_n ECS_GC_DDR, dl_run_n ECS_GC_DDR;
static uint32_t dl_op ECS_GC_DDR, dl_ss ECS_GC_DDR, dl_ds ECS_GC_DDR;
static uint32_t dl_color ECS_GC_DDR, dl_maxw ECS_GC_DDR, dl_maxh ECS_GC_DDR;

static void dl_flush_run(void) {
  if (!dl_run_n) return;
  int first = dl_n - dl_run_n;
  blit_batch_begin();
  for (int i = first; i < dl_n; i++) {
    if (dl_op == 5u)
      blit(OP_COPY, dl_src[i], dl_dst[i], dl_w[i], dl_h[i], dl_ss, dl_ds, 0u, 0u, 1u);
    else if (dl_op == 6u)
      blit(OP_COPY, dl_src[i], dl_dst[i], dl_w[i], dl_h[i], dl_ss, dl_ds, 0u, 0u, 0u);
    else
      blit(OP_FILL, 0u, dl_dst[i], dl_w[i], dl_h[i], 4u, dl_ds, dl_color, 0u, 0u);
  }
  blit_batch_end();
  g_cmds += dl_run_n;
  dl_run_n = 0;
}

/* op: 5 = colour-key blit, 6 = copy, 7 = solid fill (src ignored). */
static void dl_add(uint32_t op, uint32_t ss, uint32_t ds, uint32_t color,
                   uint32_t src, uint32_t dst, uint32_t w, uint32_t h) {
  if (dl_run_n && (op != dl_op || ss != dl_ss || ds != dl_ds || color != dl_color))
    dl_flush_run();
  if (!dl_run_n) {
    dl_op = op; dl_ss = ss; dl_ds = ds; dl_color = color;
    dl_maxw = w; dl_maxh = h;
  }
  if (w > dl_maxw) dl_maxw = w;
  if (h > dl_maxh) dl_maxh = h;
  if (dl_n >= DL_MAX) return;
  dl_src[dl_n] = src; dl_dst[dl_n] = dst; dl_w[dl_n] = w; dl_h[dl_n] = h;
  dl_n++; dl_run_n++;
}
static void dl_submit(void) { dl_flush_run(); dl_n = 0; }
'''

s = cut(s, "static void present(uint32_t base) {",
        "static const ecs_sprite_t* spr(int id)", LOW)

# Names that collide with main's firmware or game.h.
s = re.sub(r"\bMAX_ENEMY\b", "ECS_MAX_ENEMY", s)
s = re.sub(r"\bMAX_SHOT\b", "ECS_MAX_SHOT", s)
s = re.sub(r"\bMAX_FX\b", "ECS_MAX_FX", s)
s = re.sub(r"\bkills\b", "ecs_kills", s)
s = re.sub(r"\bfill_rect\b", "ecs_fill_rect", s)
s = re.sub(r"\breset_game\b", "ecs_reset_game", s)
s = re.sub(r"\bTILES\b", "ECS_TILES", s)
s = s.replace("static void present(uint32_t base)", "static void ecs_present(uint32_t base)")
s = s.replace("present(g_front)", "ecs_present(g_front)")
s = s.replace("present(g_back)", "ecs_present(g_back)")

# Remove the branch's private UART helpers and cache flush; main's hw.c owns
# those services now.
s = s.replace('static void putc_(char c) {\n'
              '  uint32_t n = 0;\n'
              '  while (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 16) & 255) == 0) {\n'
              '    if (++n > 200000u) return;                 // ~ms: give up, drop the byte\n'
              '  }\n'
              '  REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)c;\n'
              '}\n', "")
s = s.replace('static void puts_(const char* s) { while (*s) putc_(*s++); }\n', "")
s = s.replace('static void hex_(uint32_t v) { for (int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]); }\n', "")
s = s.replace('static void sync_cache(void) { __asm__ volatile(".word 0x500F\\nfence" ::: "memory"); }\n', "")

# Use unified game-center input instead of raw GPIO/UART.
old_input = s[s.index("static int uart_get(void)"):s.index("static void ai_think(void)")]
s = s.replace(old_input, "")
old_read = s[s.index("static void read_input(void) {"):s.index("// ---------------------------------------------------------------- update")]
new_read = r'''static void read_input(void) {
  GcInput in = gc_poll();
  ecs_exit = in.back != 0;
  ecs_grab = in.grab != 0;
  ecs_hold = in.hold != 0;
  in_u = (in.pad & GC_UP) != 0;
  in_d = (in.pad & GC_DOWN) != 0;
  in_l = (in.pad & GC_LEFT) != 0;
  in_r = (in.pad & GC_RIGHT) != 0;
  in_dash = (in.pad & (GC_A | GC_B)) != 0;
  key_last = GPIO_IN & 0xFu;
  if (in.ch == 'i' || in.ch == 'I') {
    show_stats = !show_stats;
    force_full = 1;
  }
  if (in.pad || in.ch) autoplay = 0;
  if (autoplay) ai_think();
}

'''
s = s.replace(old_read, new_read)

# Asset upload for the branch data that lives in the application image.
upload = r'''
static void ecs_upload_assets(void) {
  const uint32_t *atlas = (const uint32_t *)(const void *)_binary_ecs_atlas_bin_start;
  for (uint32_t i = 0; i < (uint32_t)(ECS_ATLAS_W * ECS_ATLAS_H); i++)
    REG(ECS_ATLAS_ADDR + i * 4u) = atlas[i];
  const uint32_t *tiles = (const uint32_t *)(const void *)_binary_ecs_tiles_bin_start;
  for (uint32_t i = 0; i < 65536u; i++)
    REG(TILE_ATLAS_ADDR + i * 4u) = tiles[i];
  const uint32_t *font = (const uint32_t *)(const void *)_binary_ascii8_bin_start;
  for (uint32_t i = 0; i < 95u * 64u; i++)
    REG(ECS_FONT_ADDR + i * 4u) = font[i];
  sync_cache();
  barrier();
  report("ecs_atlas=", ECS_ATLAS_W * ECS_ATLAS_H * 4u);
  report("ecs_tiles=", 262144u);
}

'''
anchor = "static const uint32_t fbs[NFB] = {FB0, FB1, FB2};"
s = s.replace(anchor, upload + anchor)

# Entry point: keep the branch's diagnostic main loop, but make it a nested
# game-center screen that returns on Q.
s = s.replace("void main(void) {", "void gc_run_ecs(uint32_t *fbin) {\n  ecs_upload_assets();")
s = s.replace('  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107; REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;\n', "")
s = s.replace('  puts_("ECS SURVIVORS - faithful port of ptidejteam/ecs-survivors (GPL-3.0)\\r\\n");\n', "")
s = s.replace('  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) { puts_("ID FAIL\\r\\n"); for (;;) {} }\n', "")
s = s.replace("    update();\n    uint32_t tu = tick_();",
              "    update();\n    if (ecs_exit) { blit_fence(); *fbin = g_back; gc_uart_report(\"exit\", \"ecs\"); return; }\n    uint32_t tu = tick_();")
s = s.replace("    present(g_back);", "    ecs_present(g_back);")
s = s.replace("    g_front = g_back;\n    fbi = (fbi + 1) % NFB;",
              "    if (ecs_grab) { present_wait(); sync_cache(); barrier(); gc_capture(V(0x10)); ecs_grab = 0; }\n"
              "    if (ecs_hold) { gc_hold_for_capture(g_back); ecs_hold = 0; }\n"
              "    g_front = g_back;\n    fbi = (fbi + 1) % NFB;")

p.write_text(s, encoding="utf-8")
