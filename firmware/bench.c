/* System benchmark: measure what this machine actually does.

   Two modes, both reachable from the launcher (menu/START pressed three times):
     scan  - fixed sweeps over the parameters that matter, one machine-readable
             "BM ..." line per point. scripts/bench_analyze.py turns them into
             px/cycle, ns/descriptor and the CPU-vs-engine crossover table.
     live  - split screen A/B. Identical work on both halves, one half done by
             the CPU into DDR and one by the engine, timed separately, so the
             eye and the counters agree.

   Timing rules (why these numbers can be trusted):
     - Engine points are fenced with blit_batch_end(): it waits for the real
       completion counters, so submission time never masquerades as throughput.
     - CPU points are reported twice, without and with sync_cache(), because the
       whole-D-cache write-back is a real cost in games but must not be folded
       into raster cost.
     - Everything goes through the normal descriptor ring with scanout running:
       this measures the whole system, not a bare engine.
     - BM_WARMUP runs are discarded, then BM_REPS are recorded; min/median/max
       are printed so a noisy point is visible instead of averaged away.

   Memory: src textures sit in the 0x4D8000..0x520000 hole (9 x 16 KiB = 144 KiB)
   and the destination is FB1, which the scanout is not showing while the bench
   owns the screen. Both are inside the engine's DMA aperture, so nothing here
   needs a wider window, and the bench uploads nothing that another game keeps. */
#include "game.h"
#include "gc_common.h"

#define BM_REPS     9
#define BM_WARMUP   2
#define BM_TEX      0x007c2000u   /* 9 x 16 KiB affine textures; right after the
                                     ECS map window, before the 0x800000 app image */
#define BM_SRC      FB1           /* page-layout source for COPY/BLEND */
#define BM_DST      FB2           /* page-layout destination; FB0 stays on screen */
/* CPU-only state (block tables, live counters) is never sampled by the engine,
   so it goes to high DDR and keeps the 12 KiB OCR hot region free. */
#define BM_DDR __attribute__((section(".gcram")))

typedef struct {
  uint32_t t_min, t_med, t_max;
  uint32_t eng;
  uint32_t cmds;
  uint32_t pixels;
  uint32_t flush;
  uint32_t flags;      /* 1=fenced 2=cpu 4=sync_cache 8=ring_stall */
} BmPoint;

static uint32_t bm_seq;

/* ---------------------------------------------------------------- utilities */
static void bm_srand(uint32_t s) { bm_seq = s ? s : 1u; }
static uint32_t bm_rand(void) {
  bm_seq ^= bm_seq << 13; bm_seq ^= bm_seq >> 17; bm_seq ^= bm_seq << 5;
  return bm_seq;
}

/* Nine samples: an insertion sort is smaller than pulling in qsort. */
static void bm_sort(uint32_t *v, unsigned n) {
  for (unsigned i = 1; i < n; i++) {
    uint32_t x = v[i];
    int j = (int)i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
}

static void bm_summarize(uint32_t *v, unsigned n, BmPoint *p) {
  bm_sort(v, n);
  p->t_min = v[0];
  p->t_med = v[(n - 1u) / 2u];
  p->t_max = v[n - 1u];
}

/* One point per line: report() starts its own line, which would split a record
   the host parser must read as a unit, so the whole line is built by hand. */
static void bm_field(const char *key, uint32_t v) { puts_(key); hex(v); }

static void bm_line(const char *name, const BmPoint *p) {
  puts_("\r\nBM ");
  puts_(name);
  bm_field(" px=", p->pixels);
  bm_field(" n=", p->cmds);
  bm_field(" t_min=", p->t_min);
  bm_field(" t_med=", p->t_med);
  bm_field(" t_max=", p->t_max);
  bm_field(" eng=", p->eng);
  bm_field(" flush=", p->flush);
  bm_field(" fl=", p->flags);
  uart_service();
}

/* ---------------------------------------------------------------- CPU side */
static void bm_cpu_fill(uint32_t dst, uint32_t w, uint32_t h, uint32_t color) {
  for (uint32_t y = 0; y < h; y++) {
    volatile uint32_t *row = (volatile uint32_t *)(uintptr_t)(dst + y * STRIDE);
    for (uint32_t x = 0; x < w; x++) row[x] = color;
  }
}

static void bm_cpu_copy(uint32_t src, uint32_t dst, uint32_t w, uint32_t h) {
  for (uint32_t y = 0; y < h; y++) {
    volatile uint32_t *s = (volatile uint32_t *)(uintptr_t)(src + y * STRIDE);
    volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(dst + y * STRIDE);
    for (uint32_t x = 0; x < w; x++) d[x] = s[x];
  }
}

/* Bit-identical to pixel_operator.v's rounded blend, so a CPU/engine pixel
   audit stays possible on this path. */
static uint32_t bm_blend(uint32_t fg, uint32_t bg) {
  unsigned a = fg >> 24, b = 255u - a;
  unsigned r = ((fg >> 16) & 255u) * a + ((bg >> 16) & 255u) * b;
  unsigned g = ((fg >> 8) & 255u) * a + ((bg >> 8) & 255u) * b;
  unsigned v = (fg & 255u) * a + (bg & 255u) * b;
  r = (r + (r >> 8) + 1u) >> 8;
  g = (g + (g >> 8) + 1u) >> 8;
  v = (v + (v >> 8) + 1u) >> 8;
  return 0xff000000u | (r << 16) | (g << 8) | v;
}

/* BLEND reads both the source texture and the destination, exactly like the
   engine's op3, so the comparison is like for like. */
static void bm_cpu_blend(uint32_t src, uint32_t dst, uint32_t w, uint32_t h) {
  for (uint32_t y = 0; y < h; y++) {
    volatile uint32_t *s = (volatile uint32_t *)(uintptr_t)(src + y * STRIDE);
    volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(dst + y * STRIDE);
    for (uint32_t x = 0; x < w; x++) d[x] = bm_blend(s[x], d[x]);
  }
}

/* ------------------------------------------------------------- engine side */
typedef struct { uint32_t op, w, h, n; } BmArgs;

/* Split `h` rows into `n` horizontal stripes: n=1 is one big rectangle, large n
   exposes the fixed per-descriptor cost that dominates small-sprite scenes. */
static void bm_hw_run(const BmArgs *a) {
  uint32_t n = a->n ? a->n : 1u;
  if (n > a->h) n = a->h;
  uint32_t rows = a->h / n, extra = a->h % n, y = 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t rh = rows + (i < extra ? 1u : 0u);
    if (!rh) continue;
    uint32_t dst = BM_DST + y * STRIDE;
    if (a->op == OP_FILL)       blit(OP_FILL, 0, dst, a->w, rh, 4u, STRIDE, 0xffff8000u, 0, 0);
    else if (a->op == OP_COPY)  blit(OP_COPY, BM_SRC, dst, a->w, rh, STRIDE, STRIDE, 0, 0, 0);
    else                        blit(OP_BLEND, BM_SRC, dst, a->w, rh, STRIDE, STRIDE, 0, 0, 0);
    y += rh;
  }
}

/* One affine sprite: 64x64 texture from BM_TEX, identity matrix, unit scale. */
static void bm_hw_affine(uint32_t tex, uint32_t x, uint32_t y) {
  blit_affine_scalars(tex, BM_DST, x, y, 64, 64,
                      0, 0, 65536, 65536, 0, 0,
                      (64u << 16) | 64u, 0xffffffffu, 0);
}

/* --------------------------------------------------------------- measuring */
/* Wait until the engine has COMPLETED `expected` more commands.

   Why not just blit_batch_end(): ring_flush_all() waits for the queue status
   (0x58: count + active) to go idle, but the DDR command fetcher runs
   asynchronously. When the whole batch is small (or the CPU publishes right
   before the fence), the fetch unit has not picked up the new tail yet, so the
   queue legitimately reads idle and the fence returns before the engine starts.
   With a background of queued work (the games) this window is masked; in a
   single-shot measurement it is not, and it produced impossible numbers
   (8.5 us to shade 57 600 pixels).

   Blit_dma reports one completion per command for op 1..4 (the op9 sprite path
   is the only amplifier, and this benchmark does not use it), so waiting for
   the completed counter (0x64) to advance by exactly the number of commands is
   an unambiguous "the engine really finished" condition. */
static void bm_hw_drain(uint32_t done_before, uint32_t expected) {
  uint32_t t0 = tick();
  while ((uint32_t)(B(0x64) - done_before) < expected) {
    if (B(0x58) & 0x200u) fail(0x200u | B(0x68));      /* engine fault */
    if (tick() - t0 > 200000000u) break;                /* 2 s guard */
  }
  blit_sample();                                        /* settle eng_cycles */
}

static void bm_point_hw(uint32_t op, uint32_t w, uint32_t h, uint32_t n, const char *name) {
  BmArgs a = { op, w, h, n };
  BmPoint p = {0};
  uint32_t samples[BM_REPS];
  extern uint32_t eng_cycles;

  p.pixels = w * h;
  for (unsigned i = 0; i < BM_WARMUP; i++) {
    blit_batch_begin(); bm_hw_run(&a); blit_batch_end();
  }
  uint32_t e0 = eng_cycles;
  uint32_t c0 = blit_cmds;
  for (unsigned i = 0; i < BM_REPS; i++) {
    uint32_t done_before = B(0x64);      /* count from before submission */
    uint32_t cmd_before = blit_cmds;
    uint32_t t0 = tick();
    blit_batch_begin(); bm_hw_run(&a); blit_batch_end();
    bm_hw_drain(done_before, blit_cmds - cmd_before);
    samples[i] = tick() - t0;
  }
  p.eng = eng_cycles - e0;
  p.cmds = (blit_cmds - c0) / BM_REPS;   /* per repetition */
  p.flags = 1u;
  bm_summarize(samples, BM_REPS, &p);
  bm_line(name, &p);
}

static void bm_point_cpu(uint32_t op, uint32_t w, uint32_t h, int sync, const char *name) {
  BmPoint p = {0};
  uint32_t samples[BM_REPS];
  p.pixels = w * h;
  p.cmds = 1u;
  p.flags = 2u | (sync ? 4u : 0u);
  for (unsigned i = 0; i < BM_WARMUP; i++) {
    if (op == OP_FILL)       bm_cpu_fill(BM_DST, w, h, 0xffff8000u);
    else if (op == OP_COPY)  bm_cpu_copy(BM_SRC, BM_DST, w, h);
    else                     bm_cpu_blend(BM_SRC, BM_DST, w, h);
    if (sync) { sync_cache(); barrier(); }
  }
  for (unsigned i = 0; i < BM_REPS; i++) {
    uint32_t t0 = tick();
    if (op == OP_FILL)       bm_cpu_fill(BM_DST, w, h, 0xffff8000u);
    else if (op == OP_COPY)  bm_cpu_copy(BM_SRC, BM_DST, w, h);
    else                     bm_cpu_blend(BM_SRC, BM_DST, w, h);
    if (sync) { sync_cache(); barrier(); }
    samples[i] = tick() - t0;
  }
  bm_summarize(samples, BM_REPS, &p);
  bm_line(name, &p);
}

/* ------------------------------------------------------------------ sweeps */
/* Area sweep at one descriptor: the slope is the marginal cost per pixel, the
   intercept is the fixed cost per command. */
static void bm_sweep_area(uint32_t op, const char *tag) {
  static const uint32_t dim[][2] = {
    { 32, 32 }, { 64, 64 }, { 128, 128 }, { 192, 192 }, { 320, 360 }
  };
  char name[20];
  for (unsigned i = 0; i < sizeof(dim) / sizeof(dim[0]); i++) {
    const char *s = tag;
    int k = 0;
    name[k++] = 's'; name[k++] = '_';
    while (*s && k < 15) name[k++] = *s++;
    name[k] = 0;
    bm_point_hw(op, dim[i][0], dim[i][1], 1, name);
    bm_point_cpu(op, dim[i][0], dim[i][1], 0, name);
    bm_point_cpu(op, dim[i][0], dim[i][1], 1, name);
  }
}

/* Descriptor-count sweep at a fixed 240x240 pixel count. All three ops share the
   same descriptor shape, so the difference between them is exactly the extra
   memory access per pixel (fill 1, copy 2, blend 3). This is the matrix that
   says whether a scene is limited by pixel volume or by command count. */
static void bm_sweep_cmds(void) {
  static const uint32_t counts[] = { 1, 2, 4, 8, 16, 32, 64, 128, 240 };
  for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
    bm_point_hw(OP_FILL,  240, 240, counts[i], "d_fill");
    bm_point_hw(OP_COPY,  240, 240, counts[i], "d_copy");
    bm_point_hw(OP_BLEND, 240, 240, counts[i], "d_blend");
  }
}

/* Texture residency: 9 distinct 64x64 textures in one frame. The cache has eight
   small slots plus one large slot, so live>8 is where a reload is unavoidable. */
static void bm_sweep_textures(void) {
  BmPoint p = {0};
  uint32_t samples[BM_REPS];
  extern uint32_t eng_cycles;

  for (uint32_t live = 1; live <= 9; live++) {
    for (unsigned i = 0; i < BM_WARMUP; i++) {
      blit_batch_begin();
      for (uint32_t k = 0; k < 16; k++)
        bm_hw_affine(BM_TEX + (k % live) * 0x4000u, (k & 3u) * 64u, (k >> 2) * 64u);
      blit_batch_end();
    }
    uint32_t e0 = eng_cycles;
    for (unsigned i = 0; i < BM_REPS; i++) {
      uint32_t done_before = B(0x64);
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t k = 0; k < 16; k++)
        bm_hw_affine(BM_TEX + (k % live) * 0x4000u, (k & 3u) * 64u, (k >> 2) * 64u);
      blit_batch_end();
      bm_hw_drain(done_before, 16u);
      samples[i] = tick() - t0;
    }
    p.pixels = 16u * 64u * 64u;
    p.cmds = 16u;
    p.eng = eng_cycles - e0;
    p.flags = 1u;
    bm_summarize(samples, BM_REPS, &p);
    puts_("\r\nBM tex_live");
    bm_field(" px=", p.pixels);
    bm_field(" n=", p.cmds);
    bm_field(" live=", live);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" t_max=", p.t_max);
    bm_field(" eng=", p.eng);
    uart_service();
  }
}

/* Fill the nine 64x64 texture slots with three recognizable patterns (each
   repeated three times, so the residency sweep still sees nine distinct tags).
   A per-pixel random fill was wrong for two reasons: it looked like snow on
   screen, and its high-frequency content made the texture-cache comparison
   meaningless. These are smooth and visually distinct. */
static void bm_make_textures(void) {
  for (uint32_t t = 0; t < 9; t++) {
    uint32_t base = BM_TEX + t * 0x4000u;
    uint32_t kind = t % 3u;
    for (uint32_t y = 0; y < 64; y++) {
      for (uint32_t x = 0; x < 64; x++) {
        uint32_t r, g, bl;
        if (kind == 0u) {
          /* vertical rainbow gradient with a soft horizontal shade */
          r = 40u + (x * 180u) / 63u;
          g = 30u + (y * 200u) / 63u;
          bl = 200u - (x * 120u) / 63u;
        } else if (kind == 1u) {
          /* concentric rings */
          int32_t dx = (int32_t)x - 32, dy = (int32_t)y - 32;
          uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
          uint32_t ring = (d2 / 64u) & 1u;
          r = ring ? 230u : 20u;
          g = ring ? 120u : 40u;
          bl = ring ? 40u : 200u;
        } else {
          /* diagonal checker */
          uint32_t c = (((x >> 3) + (y >> 3)) & 1u);
          r = c ? 30u : 220u;
          g = c ? 200u : 60u;
          bl = c ? 120u : 30u;
        }
        REG(base + y * 256u + x * 4u) = 0xff000000u | (r << 16) | (g << 8) | bl;
      }
    }
  }
  sync_cache();
  barrier();
}

/* ------------------------------------------------------------- live A/B mode

   Screen layout (640x360 buffer):

     +--------------------------------------------------------------+ y=0
     | HEADER: state, parameters, frame total, speedup, spread       |
     +---------------------------+----------------------------------+ y=BM_HUD_H
     | CPU PANEL                 | HW PANEL                         |
     |   title                   |   title                          |
     |   play area               |   play area                      |
     |   (blocks + pictures)     |   (blocks + pictures)            |
     |   stat strip              |   stat strip                     |
     +---------------------------+----------------------------------+ y=H-BM_FOOT_H
     | FOOTER: controls                                             |
     +--------------------------------------------------------------+ y=H

   The two panels are separated by a divider and each owns its own stat strip,
   so a number on the left is unambiguously the CPU path and a number on the
   right is the engine path. */

#define BM_HUD_H     92u
#define BM_FOOT_H    24u
#define BM_STRIP_H   58u
#define BM_PANEL_W   (W / 2u)
#define BM_PLAY_Y0   BM_HUD_H
#define BM_PLAY_H    (H - BM_HUD_H - BM_FOOT_H - BM_STRIP_H)

typedef struct {
  uint32_t blocks, size, images, period;
  uint32_t running, cursor;
  uint32_t cpu_us, hw_us;
  uint32_t cpu_us_raw, hw_us_raw;
  uint32_t frm_min, frm_max;
  uint32_t frames;
  uint32_t eng_cyc;        /* engine-busy cycles during the last HW half */
  uint32_t eng_pct_x10;    /* engine busy share of the HW half, tenths of % */
  uint32_t px_issued;      /* rectangle area summed for this frame (overdraw included) */
} BmLive;

static BmLive bm_live BM_DDR;

static uint32_t bm_play_max_x(void) {
  return bm_live.size < BM_PANEL_W ? BM_PANEL_W - bm_live.size : 1u;
}
static uint32_t bm_play_max_y(void) {
  return bm_live.size < BM_PLAY_H ? BM_PLAY_H - bm_live.size : 1u;
}

static void bm_live_step(uint32_t *px, uint32_t *py, uint32_t *dx, uint32_t *dy, uint32_t n) {
  int32_t mx = (int32_t)bm_play_max_x();
  int32_t my = (int32_t)bm_play_max_y();
  for (uint32_t i = 0; i < n; i++) {
    int32_t x = (int32_t)px[i] + (int32_t)dx[i];
    int32_t y = (int32_t)py[i] + (int32_t)dy[i];
    if (x < 0)  { x = 0;  dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (x > mx) { x = mx; dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (y < 0)  { y = 0;  dy[i] = (uint32_t)-((int32_t)dy[i]); }
    if (y > my) { y = my; dy[i] = (uint32_t)-((int32_t)dy[i]); }
    px[i] = (uint32_t)x; py[i] = (uint32_t)y;
  }
}

#define BM_MAX_BLOCKS 512
static uint32_t bm_px[BM_MAX_BLOCKS] BM_DDR;
static uint32_t bm_py[BM_MAX_BLOCKS] BM_DDR;
static uint32_t bm_dx[BM_MAX_BLOCKS] BM_DDR;
static uint32_t bm_dy[BM_MAX_BLOCKS] BM_DDR;

/* Tile the 64x64 slot across the whole panel width (5 tiles) and the whole play
   height (4 tiles covers 256 px vs BM_PLAY_H = 198, clipped), so the picture
   covers the panel instead of leaving a stripe. */
#define BM_TILE_COLS 5u
#define BM_TILE_ROWS 4u

static void bm_live_picture_cpu(uint32_t fb, uint32_t src) {
  for (uint32_t ty = 0; ty < BM_TILE_ROWS; ty++)
    for (uint32_t tx = 0; tx < BM_TILE_COLS; tx++)
      for (uint32_t y = 0; y < 64u; y++) {
        uint32_t py = BM_PLAY_Y0 + ty * 64u + y;
        if (py >= BM_PLAY_Y0 + BM_PLAY_H) break;
        for (uint32_t x = 0; x < 64u; x++)
          REG(fb + py * STRIDE + (tx * 64u + x) * 4u) =
              REG(src + y * 256u + x * 4u);
      }
}

static void bm_live_picture_hw(uint32_t fb, uint32_t src) {
  for (uint32_t ty = 0; ty < BM_TILE_ROWS; ty++) {
    uint32_t py = BM_PLAY_Y0 + ty * 64u;
    if (py >= BM_PLAY_Y0 + BM_PLAY_H) break;
    for (uint32_t tx = 0; tx < BM_TILE_COLS; tx++)
      blit(OP_COPY, src, fb + py * STRIDE + (BM_PANEL_W + tx * 64u) * 4u,
           64, 64, 256u, STRIDE, 0, 0, 0);
  }
}

static int bm_live_frame(uint32_t fb) {
  BmLive *L = &bm_live;
  uint32_t n = L->blocks;
  uint32_t t0, dt_cpu, dt_hw;
  uint32_t src = 0, use_pic = 0;

  if (L->running) {
    bm_live_step(bm_px, bm_py, bm_dx, bm_dy, n);
    L->cursor++;
  }
  if (L->images && L->period) {
    uint32_t img = (L->cursor / L->period) % L->images;
    src = BM_TEX + img * 0x4000u;
    use_pic = 1;
  }

  /* Pixels the engine/CPU are asked to shade. Each rectangle costs its full
     area even where it overlaps, so this is a shade-volume count, not a screen
     coverage count - which is exactly what the engines' cost tracks. */
  {
    uint32_t px = BM_PANEL_W * BM_PLAY_H;              /* full-panel clear */
    if (use_pic) {
      uint32_t rows = BM_PLAY_H / 64u;
      uint32_t left = BM_PLAY_H - rows * 64u;
      px += BM_TILE_COLS * (rows * 64u * 64u);
      if (left) px += BM_TILE_COLS * (left * 64u);
    }
    px += n * L->size * L->size;
    L->px_issued = px;
  }

  /* CPU panel: software raster into DDR, timed with write-back. */
  t0 = tick();
  /* Background covers the play area only: the header, stat strip and footer
     are drawn afterwards and must not be painted over by the timed path. */
  bm_cpu_fill(fb + BM_PLAY_Y0 * STRIDE, BM_PANEL_W, BM_PLAY_H, 0xff05070cu);
  if (use_pic) bm_live_picture_cpu(fb, src);
  for (uint32_t i = 0; i < n; i++)
    bm_cpu_fill(fb + (BM_PLAY_Y0 + bm_py[i]) * STRIDE + bm_px[i] * 4u,
                L->size, L->size, 0xffff8000u);
  sync_cache();
  barrier();
  dt_cpu = tick() - t0;

  /* HW panel: engine fills, batched then fenced. */
  {
    extern uint32_t eng_cycles;
    L->eng_cyc = eng_cycles;       /* baseline before this half */
  }
  t0 = tick();
  blit_batch_begin();
  blit(OP_FILL, 0, fb + BM_PLAY_Y0 * STRIDE + BM_PANEL_W * 4u, BM_PANEL_W, BM_PLAY_H,
       4u, STRIDE, 0xff05070cu, 0, 0);
  if (use_pic) bm_live_picture_hw(fb, src);
  for (uint32_t i = 0; i < n; i++)
    blit(OP_FILL, 0, fb + (BM_PLAY_Y0 + bm_py[i]) * STRIDE + (BM_PANEL_W + bm_px[i]) * 4u,
         L->size, L->size, 4u, STRIDE, 0xffff8000u, 0, 0);
  blit_batch_end();
  dt_hw = tick() - t0;
  {
    extern uint32_t eng_cycles;
    L->eng_cyc = eng_cycles - L->eng_cyc;   /* cycles spent in this HW half */
    /* One conversion, used by both the strip and the verdict, so they can never
       disagree. cycles are 10 ns; hw_us is microseconds. */
    L->eng_pct_x10 = (uint32_t)(((uint64_t)L->eng_cyc * 10000u) /
                                ((uint64_t)(L->hw_us_raw ? L->hw_us_raw : 1u) * 1000u));
  }

  L->cpu_us_raw = dt_cpu / 100u;
  L->hw_us_raw = dt_hw / 100u;
  if (!L->frames) {
    L->cpu_us = L->cpu_us_raw;
    L->hw_us = L->hw_us_raw;
    L->frm_min = L->cpu_us_raw + L->hw_us_raw;
    L->frm_max = L->frm_min;
  } else {
    L->cpu_us = (L->cpu_us * 7u + L->cpu_us_raw) / 8u;
    L->hw_us = (L->hw_us * 7u + L->hw_us_raw) / 8u;
    uint32_t frm = L->cpu_us_raw + L->hw_us_raw;
    if (frm < L->frm_min) L->frm_min = frm;
    if (frm > L->frm_max) L->frm_max = frm;
  }
  L->frames++;
  return 0;
}

static char *bm_put(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *bm_fix(char *p, uint32_t v, unsigned digits) {
  static const uint32_t pow10[4] = { 1u, 10u, 100u, 1000u };
  uint32_t d = pow10[digits], ip = v / d, fp = v % d;
  char tmp[12]; int n = 0;
  if (!ip) tmp[n++] = '0';
  while (ip) { tmp[n++] = (char)('0' + ip % 10u); ip /= 10u; }
  while (n) *p++ = tmp[--n];
  if (digits) {
    *p++ = '.';
    for (int k = (int)digits - 1; k >= 0; k--) *p++ = (char)('0' + (fp / pow10[k]) % 10u);
  }
  return p;
}
#define BM_MS_X100(us)    ((us) / 10u)
#define BM_FPS_X10(us)    ((us) ? (10000000u / (us)) : 0u)
#define BM_MPX_X10(px,us) ((us) ? (((px) * 10u) / (us)) : 0u)

static void bm_live_band(uint32_t fb) {
  ui_geom_begin(fb);
  ui_rect(fb, 0, 0, W, BM_HUD_H, 0xff05070cu);
  /* The stat strip is outside both timed play areas, so it must be cleared
     here; otherwise whatever the launcher left in this buffer shows through. */
  ui_rect(fb, 0, H - BM_FOOT_H - BM_STRIP_H, W, BM_STRIP_H, 0xff05070cu);
  ui_rect(fb, 0, H - BM_FOOT_H, W, BM_FOOT_H, 0xff05070cu);
  ui_rect(fb, 0, BM_HUD_H - 1, W, 1, 0xff22314fu);
  ui_rect(fb, 0, H - BM_FOOT_H, W, 1, 0xff22314fu);
  ui_rect(fb, BM_PANEL_W - 1, BM_HUD_H, 2, H - BM_HUD_H - BM_FOOT_H, 0xff22314fu);
  ui_text_begin();
}

static void bm_live_panel_stats(uint32_t fb, int right, uint32_t us,
                                uint32_t pct_x10, const char *tag, uint32_t color) {
  char line[48], *p;
  int x0 = right ? (int)BM_PANEL_W + 8 : 8;
  int sy = (int)(H - BM_FOOT_H - BM_STRIP_H);

  /* The title lives in the header band: anything drawn inside the play area
     would be painted over by the timed background. */
  (void)sy;
  (void)tag;
  (void)color;

  p = bm_put(line, "TIME  ");
  p = bm_fix(p, BM_MS_X100(us), 2);
  p = bm_put(p, "ms");
  *p = 0;
  draw_text_raw(fb, x0, sy + 2, line, 0xffe2e8f0u);

  p = bm_put(line, "FPS   ");
  p = bm_fix(p, BM_FPS_X10(us), 1);
  *p = 0;
  draw_text_raw(fb, x0, sy + 16, line, 0xffe2e8f0u);

  /* Pixels actually shaded: full panel background + picture tiles + blocks.
     The background is charged to both paths, so the rate stays comparable. */
  p = bm_put(line, "RATE  ");
  p = bm_fix(p, BM_MPX_X10(bm_live.px_issued, us), 1);
  p = bm_put(p, "Mpx/s");
  *p = 0;
  draw_text_raw(fb, x0, sy + 30, line, 0xff94a3b8u);

  /* Effective pixels per engine cycle: how productive the engine was while it
     was busy. The design peak is 2.0; far below that means it spent the busy
     cycles waiting on DDR rather than shading. HW panel only. */
  if (right) {
    uint32_t px = bm_live.px_issued;
    p = bm_put(line, "EFF ");
    if (pct_x10 && us) {
      uint32_t cyc = (uint32_t)(((uint64_t)pct_x10 * (uint64_t)us) / 10u);
      p = bm_fix(p, cyc ? (uint32_t)(((uint64_t)px * 100u) / cyc) : 0u, 2);
      p = bm_put(p, " px/clk");
    } else {
      p = bm_put(p, "--");
    }
    *p = 0;
    /* Bottom line of the HW strip; the strip is 52 px tall (title row excluded),
       so sy+44 still fits above the footer. */
    draw_text_raw(fb, x0, sy + 44, line, 0xff38bdf8u);
  }

  /* busy is this half's engine-busy cycles (10 ns each); `us` is its wall time.
     percent = (cycles*10ns) / (us*1000ns) * 100. */
  p = bm_put(line, "ENG ");
  p = bm_fix(p, pct_x10, 1);
  p = bm_put(p, "%");
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 2, line, 0xff64748bu);

  p = bm_put(line, "CMDS ");
  p = bm_fix(p, bm_live.blocks + 1u + (bm_live.images && bm_live.period ? 9u : 0u), 0);
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 16, line, 0xff64748bu);

  p = bm_put(line, "BLK ");
  p = bm_fix(p, bm_live.blocks, 0);
  p = bm_put(p, " SZ ");
  p = bm_fix(p, bm_live.size, 0);
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 30, line, 0xff64748bu);
}

static void bm_live_draw_hud(uint32_t fb) {
  char line[80], *p;
  uint32_t cpu_us = bm_live.cpu_us, hw_us = bm_live.hw_us;
  uint32_t tot = cpu_us + hw_us;

  bm_live_band(fb);

  draw_text_raw(fb, 6, 4, bm_live.running ? "LIVE" : "PAUSE",
           bm_live.running ? 0xff4ade80u : 0xfff87171u);

  p = bm_put(line, "BLK");
  p = bm_fix(p, bm_live.blocks, 0);
  p = bm_put(p, "  SZ");
  p = bm_fix(p, bm_live.size, 0);
  p = bm_put(p, "  IMG");
  p = bm_fix(p, bm_live.images, 0);
  p = bm_put(p, "  PER");
  p = bm_fix(p, bm_live.period, 0);
  *p = 0;
  draw_text_raw(fb, 64, 4, line, 0xff94a3b8u);

  p = bm_put(line, "FRAME ");
  p = bm_fix(p, BM_MS_X100(tot), 2);
  p = bm_put(p, "ms  ");
  p = bm_fix(p, BM_FPS_X10(tot), 1);
  p = bm_put(p, "fps");
  *p = 0;
  draw_text_raw(fb, 6, 20, line, 0xffffffffu);

  p = bm_put(line, "SPEEDUP ");
  if (hw_us && cpu_us) { p = bm_fix(p, (cpu_us * 100u) / hw_us, 2); p = bm_put(p, "x"); }
  else p = bm_put(p, "--");
  p = bm_put(p, "   CPU/HW");
  *p = 0;
  draw_text_raw(fb, 6, 36, line, 0xff4ade80u);

  p = bm_put(line, "MIN ");
  p = bm_fix(p, BM_MS_X100(bm_live.frm_min), 2);
  p = bm_put(p, "ms   MAX ");
  p = bm_fix(p, BM_MS_X100(bm_live.frm_max), 2);
  p = bm_put(p, "ms   N ");
  p = bm_fix(p, bm_live.frames, 0);
  *p = 0;
  draw_text_raw(fb, 6, 52, line, 0xffcbd5e1u);

  /* Bottleneck verdict, computed from the same smoothed value the HW strip
     shows. eng_cyc is cycles (10 ns); hw_us is microseconds.
       share_x10 = cycles*10ns / (us*1000ns) * 1000  -> tenths of a percent
     Short labels, placed with a right margin that fits the 8 px ASCII font. */
  {
    uint32_t cmds = bm_live.blocks + 1u + (bm_live.images && bm_live.period ? 9u : 0u);
    uint32_t share_x10 = bm_live.eng_pct_x10;   /* measured once, same as the strip */
    const char *verdict;
    uint32_t vcol;
    if (share_x10 >= 700u) {
      uint32_t px = bm_live.px_issued;
      uint32_t cyc = hw_us ? (uint32_t)(((uint64_t)share_x10 * hw_us) / 10u) : 0u;
      uint32_t eff_x100 = cyc ? (uint32_t)(((uint64_t)px * 100u) / cyc) : 0u;
      if (eff_x100 < 150u) { verdict = "DDR";    vcol = 0xfff87171u; }
      else                 { verdict = "ENGINE"; vcol = 0xff38bdf8u; }
    }
    else if (cmds >= 100u)      { verdict = "DESC";   vcol = 0xfff87171u; }
    else if (share_x10 >= 400u) { verdict = "MIXED";  vcol = 0xfffbbf24u; }
    else                        { verdict = "SUBMIT"; vcol = 0xfff87171u; }
    p = bm_put(line, "BOTTLENECK ");
    p = bm_put(p, verdict);
    *p = 0;
    {
      /* 9 px advance per ASCII glyph (8 px cell + 1 px gap), the same rule
         draw_text() and hub.c's text_w() use. */
      uint32_t wpx = 9u * (uint32_t)(p - line);
      uint32_t x = (wpx + 6u < (uint32_t)W) ? (uint32_t)W - 6u - wpx : 0u;
      draw_text_raw(fb, x, 4, line, vcol);
    }
  }

  p = bm_put(line, "RAW   cpu ");
  p = bm_fix(p, BM_MS_X100(bm_live.cpu_us_raw), 2);
  p = bm_put(p, "ms  hw ");
  p = bm_fix(p, BM_MS_X100(bm_live.hw_us_raw), 2);
  p = bm_put(p, "ms");
  *p = 0;
  draw_text_raw(fb, 6, 68, line, 0xff64748bu);

  /* Panel titles sit in the header band. */
  draw_text_raw(fb, 6, 76, "CPU  SOFTWARE RASTER", 0xfffbbf24u);
  draw_text_raw(fb, (uint32_t)BM_PANEL_W + 8, 76, "HW  ENGINE", 0xff38bdf8u);
  bm_live_panel_stats(fb, 0, cpu_us, 0, "CPU", 0xfffbbf24u);
  bm_live_panel_stats(fb, 1, hw_us, bm_live.eng_pct_x10, "HW", 0xff38bdf8u);

  draw_text_raw(fb, 6, H - 18,
           "A RUN/PAUSE  B CLEAR  UP/DN BLOCKS  L/R SIZE  Y IMG+PERIOD  START EXIT",
           0xff94a3b8u);
  ui_end();
}

/* ---------------------------------------------------------------- entry */
void gc_run_bench(uint32_t *fbin) {
  uint32_t saved_triple = triple_buffer;
  uint32_t fb;

  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) fail(1);
  blit_fence();
  present_wait();
  /* Park the scanout on FB0 and use FB1/FB2 as scratch: the engine points write
     FB2 and read FB1, so neither may be the displayed buffer. */
  triple_buffer = 0;
  if (V(0x10) != FB0) { present(FB0); present_wait(); }
  fb = V(0x10) == FB0 ? FB1 : FB0;

  bm_make_textures();
  bm_cpu_fill(BM_DST, W, H, 0xff101820u);
  sync_cache();
  barrier();

  puts_("\r\nBM begin rev=");
  hex(V(0));
  bm_field(" queue=", B(0x50) == 0x51424c31u);
  bm_field(" ring=", B(0xbc) == 0x46455431u);
  bm_field(" rdp2=", B(0xa8) == 0x52445032u);
  bm_field(" wrp2=", B(0xac) == 0x57525032u);
  bm_field(" dual=", dual_sample);
  uart_service();

  bm_sweep_area(OP_FILL,  "fill");
  bm_sweep_area(OP_COPY,  "copy");
  bm_sweep_area(OP_BLEND, "blend");
  bm_sweep_cmds();
  bm_sweep_textures();

  puts_("\r\nBM end\r\n");
  uart_service();

  /* Interactive phase: split screen, D-pad adjusts, A runs/pauses, B resets,
     START leaves. Kept after the scan so a headless run finishes on its own. */
  bm_live.blocks = 64; bm_live.size = 16; bm_live.images = 3;
  bm_live.period = 8; bm_live.running = 1; bm_live.cursor = 0;
  bm_srand(0x5eed1234u);
  for (uint32_t i = 0; i < BM_MAX_BLOCKS; i++) {
    bm_px[i] = bm_rand() % 300u; bm_py[i] = bm_rand() % 300u;
    bm_dx[i] = 1u + bm_rand() % 3u; bm_dy[i] = 1u + bm_rand() % 3u;
    if (bm_rand() & 1u) bm_dx[i] = (uint32_t)-((int32_t)bm_dx[i]);
    if (bm_rand() & 1u) bm_dy[i] = (uint32_t)-((int32_t)bm_dy[i]);
  }
  gc_reset_input();
  gc_uart_report("bench", "live");

  for (;;) {
    GcInput in = gc_poll();
    if (in.back) break;
    if (in.rise & GC_A) bm_live.running ^= 1u;
    if (in.rise & GC_B) {
      bm_live.cpu_us = bm_live.hw_us = 0;
      bm_live.frames = 0;
    }
    if (in.rise & GC_UP)   { if (bm_live.blocks < 512) bm_live.blocks += 32; }
    if (in.rise & GC_DOWN) { if (bm_live.blocks > 0)   bm_live.blocks -= 32; }
    if (in.rise & GC_RIGHT){ if (bm_live.size < 96) bm_live.size += 8; }
    if (in.rise & GC_LEFT) { if (bm_live.size > 8)  bm_live.size -= 8; }
    if (in.rise & GC_Y)    { bm_live.images = (bm_live.images + 3u) % 4u;
                             bm_live.period = bm_live.period >= 32u ? 1u : bm_live.period * 2u; }
    if (in.rt >= 24u)      { if (!bm_live.period) bm_live.period = 1u;
                             bm_live.period = bm_live.period >= 32u ? 1u : bm_live.period * 2u; }

    bm_live_frame(fb);
    bm_live_draw_hud(fb);
    fb = present(fb);
    if (in.grab) {
      present_wait(); sync_cache(); barrier();
      gc_capture(V(0x10));
    }
    if (in.hold) gc_hold_for_capture(fb);
    if ((bm_live.frames % 120u) == 0u) {
      gc_uart_report("bench", "live");
      bm_field(" bm_cpu_us=", bm_live.cpu_us);
      bm_field(" bm_hw_us=", bm_live.hw_us);
      bm_field(" bm_blocks=", bm_live.blocks);
      bm_field(" bm_size=", bm_live.size);
      bm_field(" bm_run=", bm_live.running);
      bm_field(" bm_engpct=", bm_live.eng_pct_x10);
      bm_field(" bm_engcyc=", bm_live.eng_cyc);
    }
  }

  blit_fence();
  present_wait();
  triple_buffer = saved_triple;
  *fbin = fb;
  gc_reset_input();
  gc_uart_report("exit", "bench");
}
