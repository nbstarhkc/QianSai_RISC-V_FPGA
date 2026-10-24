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

/* hw.c: raw ring slot reservation, exported for the stream sprite feeder. */
extern uint32_t *blit_ring_slot_raw(void);

#define BM_REPS     9
#define BM_WARMUP   2
#define BM_TEX      0x007c2000u   /* 9 x 16 KiB affine textures; right after the
                                     ECS map window, before the 0x800000 app image */
#define BM_SRC      FB1           /* page-layout source for COPY/BLEND */
/* 640x480 scratch: FB2 is only reserved (not presented), and the font lives at
   0x5A0000, so use the free 0x680000..0x7AC000 gap before BM_TEX. */
#define BM_DST      0x00680000u
/* CPU-only state (block tables, live counters) is never sampled by the engine,
   so it goes to high DDR and keeps the 12 KiB OCR hot region free. */
#define BM_DDR __attribute__((section(".gcram")))

typedef struct {
  uint32_t t_min, t_med, t_max;
  uint32_t sub_min, sub_med, sub_max;   /* submit-only time (before the fence) */
  uint32_t wait_min, wait_med;          /* fence + exact drain */
  uint32_t flushes;                     /* ring publishes during one repetition */
  uint32_t flush_ns;                    /* ticks inside those publishes */
  uint32_t stalls;                      /* ring_slot() back-pressure events */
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
  /* Split the measurement: sub = CPU issuing the batch, wait = fence + drain,
     fl# = ring publishes, fns = ticks inside them, st# = ring back-pressure. */
  bm_field(" sub=", p->sub_min);
  bm_field(" wait=", p->wait_min);
  bm_field(" fl#=", p->flushes);
  bm_field(" fns=", p->flush_ns);
  bm_field(" st#=", p->stalls);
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
  /* No blit_sample() here: it shares queue_cycles with blit_fence() and the
     resulting interleaving produced zero/negative deltas. */
}

static void bm_point_hw(uint32_t op, uint32_t w, uint32_t h, uint32_t n, const char *name) {
  BmArgs a = { op, w, h, n };
  BmPoint p = {0};
  uint32_t samples[BM_REPS];

  p.pixels = w * h;
  for (unsigned i = 0; i < BM_WARMUP; i++) {
    blit_batch_begin(); bm_hw_run(&a); blit_batch_end();
  }
  /* Engine cycles are read straight from the counter (B(0x60)) rather than via
     eng_cycles: that accumulator is advanced by blit_fence()/blit_sample()
     through a shared baseline, and mixing it with our own sampling produced
     "engine > wall" deltas. The counter itself is monotonic and race-free. */
  blit_fence();                          /* no residue from the caller */
  uint32_t e0 = B(0x60);
  uint32_t c0 = blit_cmds;
  uint32_t subs[BM_REPS], waits[BM_REPS];
  p.flushes = ring_flushes;
  p.flush_ns = ring_flush_ticks;
  p.stalls = ring_stalls;

  for (unsigned i = 0; i < BM_REPS; i++) {
    uint32_t done_before = B(0x64);      /* count from before submission */
    uint32_t cmd_before = blit_cmds;
    uint32_t t0 = tick();
    blit_batch_begin(); bm_hw_run(&a);
    uint32_t t1 = tick();                /* batch issued, not yet fenced */
    blit_batch_end();
    bm_hw_drain(done_before, blit_cmds - cmd_before);
    uint32_t t2 = tick();
    subs[i] = t1 - t0;
    waits[i] = t2 - t1;
    samples[i] = t2 - t0;
  }
  p.eng = (B(0x60) - e0) / BM_REPS;      /* per repetition, like t_* */
  p.cmds = (blit_cmds - c0) / BM_REPS;   /* per repetition */
  p.flags = 1u;
  /* Per-repetition deltas for the ring counters. */
  p.flushes = (ring_flushes - p.flushes) / BM_REPS;
  p.flush_ns = (ring_flush_ticks - p.flush_ns) / BM_REPS;
  p.stalls = (ring_stalls - p.stalls) / BM_REPS;
  p.sub_min = subs[0]; p.wait_min = waits[0];
  for (unsigned i = 1; i < BM_REPS; i++) {
    if (subs[i] < p.sub_min) p.sub_min = subs[i];
    if (waits[i] < p.wait_min) p.wait_min = waits[i];
  }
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
    blit_fence();   /* isolate from the previous point */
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

/* Call-overhead probe. ring_slot() and ring_commit() are .text.ddr functions
   called once per descriptor; blit() itself lives in OCR. This measures what a
   bare call into that code costs, with no descriptor stores in between, so the
   remainder of the 262 cycles can be attributed to either the call machinery or
   the stores.

   blit_ring_slot_raw() is the already-exposed wrapper (hw.c); it has no side
   effects other than the back-pressure check, so calling it in a loop is safe.
   blit_ring_commit_raw() is NOT called here: it advances the producer index and
   would make the fetcher execute stale slots. */
static void bm_sweep_call(void) {
  uint32_t samples[BM_REPS];
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    volatile uint32_t acc = 0;
    for (uint32_t k = 0; k < 240u; k++) {
      uint32_t *slot = blit_ring_slot_raw();
      acc += (uint32_t)(uintptr_t)slot;
    }
    (void)acc;
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_slotcall");
  bm_field(" n=", 240u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();
}

/* Same loop shape but with no call at all: isolates loop overhead. */
static void bm_sweep_looponly(void) {
  uint32_t samples[BM_REPS];
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    volatile uint32_t acc = 0;
    for (uint32_t k = 0; k < 240u; k++) acc += k;
    (void)acc;
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_looponly");
  bm_field(" n=", 240u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();
}

/* Bookkeeping probe: reproduce what ring_commit() does per descriptor, without
   the engine or the ring buffer, to see how much of the 2.64 us is the
   read-modify-write on the ring counters.

   The counters (r_submitted, r_reclaimed, r_cleaned, r_base) live in on-chip
   .bss, deliberately, so they survive the periodic whole-D-cache flush. That
   also means they are NOT in DDR and NOT in the D-cache's write-back path -
   the cost profile can therefore differ from a plain DDR store. This probe
   separates "store the 11-word descriptor" from "advance the bookkeeping". */
static volatile uint32_t bm_bk_a, bm_bk_b, bm_bk_c, bm_bk_d;

static uint32_t bm_book_probe(uint32_t n, int do_counters, int do_publish) {
  uint32_t t0 = tick();
  for (uint32_t i = 0; i < n; i++) {
    if (do_counters) {
      bm_bk_a = bm_bk_a + 1u;                  /* r_submitted++ */
      if ((bm_bk_a & 63u) == 0u) {             /* publish every 64 */
        if (do_publish) {
          bm_bk_c = bm_bk_a;                   /* r_cleaned = r_submitted */
          /* the real path also does sync_cache() here; measured separately */
        }
      }
      bm_bk_b = bm_bk_b;                       /* r_reclaimed touch */
    }
  }
  return tick() - t0;
}

static void bm_sweep_bookkeeping(void) {
  static const uint32_t counts[] = { 240u };
  for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
    uint32_t n = counts[i];
    uint32_t samples[BM_REPS];

    /* (a) stores only, no bookkeeping */
    for (unsigned r = 0; r < BM_REPS; r++)
      samples[r] = bm_book_probe(n, 0, 0);
    bm_sort(samples, BM_REPS);
    puts_("\r\nBM k_none");
    bm_field(" n=", n); bm_field(" t_min=", samples[0]);
    bm_field(" fl=", 4u);
    uart_service();

    /* (b) counters only */
    for (unsigned r = 0; r < BM_REPS; r++)
      samples[r] = bm_book_probe(n, 1, 0);
    bm_sort(samples, BM_REPS);
    puts_("\r\nBM k_counters");
    bm_field(" n=", n); bm_field(" t_min=", samples[0]);
    bm_field(" fl=", 4u);
    uart_service();

    /* (c) counters + publish bookkeeping (no sync_cache) */
    for (unsigned r = 0; r < BM_REPS; r++)
      samples[r] = bm_book_probe(n, 1, 1);
    bm_sort(samples, BM_REPS);
    puts_("\r\nBM k_counters_pub");
    bm_field(" n=", n); bm_field(" t_min=", samples[0]);
    bm_field(" fl=", 4u);
    uart_service();

    /* (d) the APB read ring_slot() performs when the ring is full */
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t t0 = tick();
      volatile uint32_t acc = 0;
      for (uint32_t k = 0; k < 16u; k++) acc += B(0xb8);
      (void)acc;
      samples[r] = tick() - t0;
    }
    bm_sort(samples, BM_REPS);
    puts_("\r\nBM k_apb16");
    bm_field(" n=", 16u); bm_field(" t_min=", samples[0]);
    bm_field(" fl=", 4u);
    uart_service();

    /* (e) the APB write ring_commit() performs when publishing */
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t t0 = tick();
      for (uint32_t k = 0; k < 16u; k++) B(0xb4) = k;
      samples[r] = tick() - t0;
    }
    bm_sort(samples, BM_REPS);
    puts_("\r\nBM k_apbwr16");
    bm_field(" n=", 16u); bm_field(" t_min=", samples[0]);
    bm_field(" fl=", 4u);
    uart_service();
  }
}

/* Pure store-cost probe: writes the same 11-word descriptor pattern N times
   into a caller-supplied base, with a caller-supplied stride, and returns the
   tick delta. No engine involvement, no ring bookkeeping - this isolates the
   memory system's reaction to the write pattern.

   Purpose: test the cache-aliasing hypothesis. The real ring uses a 4 KiB
   stride inside a 4 KiB 1-way D-cache, so every slot maps to the same sets.
   By timing the same writes at several strides we can see whether that
   pattern is actually paying a miss+writeback per descriptor. */
static uint32_t bm_store_probe(uint32_t base, uint32_t stride, uint32_t n, uint32_t phase) {
  uint32_t t0 = tick();
  for (uint32_t i = 0; i < n; i++) {
    volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(base + (i & 63u) * stride);
    /* Same 11 stores ring_emit_blit performs, with a value that depends on the
       iteration so the compiler cannot fold them away. */
    uint32_t v = phase + i;
    d[0] = 1u;       d[1] = v;        d[2] = base;   d[3] = 1u;
    d[4] = 1u;       d[5] = STRIDE;   d[6] = STRIDE; d[7] = 0xffff8000u;
    d[8] = 0u;       d[9] = 0u;       d[10] = 32u;
  }
  return tick() - t0;
}

/* Stride sweep. Each stride gets its own 256 KiB window so the buffers do not
   overlap; 64 slots x stride must fit, hence the size check. */
static void bm_sweep_cache(void) {
  static const uint32_t strides[] = { 64u, 128u, 256u, 1024u, 4096u };
  static const char *const names[] = { "c_s64", "c_s128", "c_s256", "c_s1k", "c_s4k" };

  for (unsigned si = 0; si < sizeof(strides) / sizeof(strides[0]); si++) {
    uint32_t stride = strides[si];
    uint32_t need = 64u * stride;
    uint32_t base = BM_TEX;                    /* reuse the scratch region */
    if (need > 9u * 0x4000u) continue;         /* does not fit: skip */

    /* Warm the window once so we measure steady state, not first-touch. */
    (void)bm_store_probe(base, stride, 256u, 0u);

    uint32_t samples[BM_REPS];
    for (unsigned r = 0; r < BM_REPS; r++)
      samples[r] = bm_store_probe(base, stride, 240u, (uint32_t)r);

    BmPoint p = {0};
    p.pixels = 0;
    p.cmds = 240u;
    p.flags = 4u;                              /* cpu + no sync: pure stores */
    p.sub_min = samples[0];
    for (unsigned r = 1; r < BM_REPS; r++) if (samples[r] < p.sub_min) p.sub_min = samples[r];
    /* Reuse the summary fields: min/med/max over the store probes. */
    for (unsigned r = 0; r < BM_REPS; r++) samples[r] = samples[r];
    {
      uint32_t tmp[BM_REPS];
      for (unsigned r = 0; r < BM_REPS; r++) tmp[r] = samples[r];
      bm_sort(tmp, BM_REPS);
      p.t_min = tmp[0]; p.t_med = tmp[(BM_REPS - 1u) / 2u]; p.t_max = tmp[BM_REPS - 1u];
    }
    p.sub_min = p.t_min;
    p.wait_min = p.t_med;
    puts_("\r\nBM ");
    puts_(names[si]);
    bm_field(" stride=", stride);
    bm_field(" n=", 240u);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" t_max=", p.t_max);
    bm_field(" fl=", 4u);
    uart_service();
  }
}

/* Submit-path sweep: `n` independent one-pixel commands. The engine's per-command
   work is a few setup cycles, so the measured time is dominated by the CPU side
   of submission: ring_slot, the descriptor stores, ring_commit and the periodic
   whole-D-cache publish.

   These are issued with explicit blit() calls rather than through bm_hw_run():
   that helper splits a rectangle into `h` stripes, so a 1x1 rectangle can only
   ever produce one command. */
static void bm_sweep_submit(void) {
  static const uint32_t counts[] = { 1, 2, 4, 8, 16, 32, 64, 128, 240 };
  for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
    uint32_t n = counts[i];
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS], waits[BM_REPS];

    p.pixels = n;                  /* 1 px per command */
    p.cmds = n;                    /* not measured from blit_cmds: fixed here */
    p.flags = 1u;

    for (unsigned w = 0; w < BM_WARMUP; w++) {
      blit_batch_begin();
      for (uint32_t k = 0; k < n; k++)
        blit(OP_FILL, 0, BM_DST + (k & 63u) * 4u, 1, 1, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
    }
    uint32_t e0 = B(0x60);
    uint32_t fl0 = ring_flushes, fn0 = ring_flush_ticks, st0 = ring_stalls;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* drain the previous repetition, untimed */
      uint32_t done_before = B(0x64);
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t k = 0; k < n; k++)
        blit(OP_FILL, 0, BM_DST + (k & 63u) * 4u, 1, 1, 4u, STRIDE, 0xffff8000u, 0, 0);
      uint32_t t1 = tick();
      blit_batch_end();
      bm_hw_drain(done_before, n);
      uint32_t t2 = tick();
      subs[r] = t1 - t0;
      waits[r] = t2 - t1;
      samples[r] = t2 - t0;
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.flushes = (ring_flushes - fl0) / BM_REPS;
    p.flush_ns = (ring_flush_ticks - fn0) / BM_REPS;
    p.stalls = (ring_stalls - st0) / BM_REPS;
    p.sub_min = subs[0]; p.wait_min = waits[0];
    for (unsigned r = 1; r < BM_REPS; r++) {
      if (subs[r] < p.sub_min) p.sub_min = subs[r];
      if (waits[r] < p.wait_min) p.wait_min = waits[r];
    }
    bm_summarize(samples, BM_REPS, &p);
    bm_line("s_cmd", &p);
  }
}

/* Texture residency: 9 distinct 64x64 textures in one frame. The cache has eight
   small slots plus one large slot, so live>8 is where a reload is unavoidable. */
static void bm_sweep_textures(void) {
  BmPoint p = {0};
  uint32_t samples[BM_REPS];

  for (uint32_t live = 1; live <= 9; live++) {
    blit_fence();   /* isolate from the previous texture count */
    for (unsigned i = 0; i < BM_WARMUP; i++) {
      blit_batch_begin();
      for (uint32_t k = 0; k < 16; k++)
        bm_hw_affine(BM_TEX + (k % live) * 0x4000u, (k & 3u) * 64u, (k >> 2) * 64u);
      blit_batch_end();
    }
    blit_fence();
    uint32_t e0 = B(0x60);
    for (unsigned i = 0; i < BM_REPS; i++) {
      blit_fence();   /* untimed: drain the previous repetition */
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
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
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
#define BM_MAX_BLOCKS 2048

/* One 8-byte record per random block. Four separate uint32 arrays were all
   4 KiB-aligned, so the 4 KiB/1-way D-cache mapped them to the same set: every
   descriptor load evicted the previous array's line (measured 6.6 us/descriptor
   in the 2048-random SUB path). Packing x,y,w,h into one sequential record lets
   one cache line cover four blocks. */
typedef BlitRect BmRect;

typedef struct {
  uint32_t blocks, size, images, period;
  uint32_t rand_rect;      /* 1: per-block w/h in [2,16] */
  uint32_t cursor;
  uint32_t run_cpu, run_hw;   /* independent half enables */
  uint32_t stop_seen;         /* buffers whose stopped panel was cleared */
  uint32_t cpu_us, hw_us;
  uint32_t cpu_us_raw, hw_us_raw;
  uint32_t frm_min, frm_max;
  uint32_t frames;
  uint32_t eng_cyc;        /* engine-busy cycles during the last HW half */
  uint32_t eng_pct_x10;    /* engine busy share of the HW half, tenths of % */
  uint32_t px_issued;      /* rectangle area summed for this frame (overdraw included) */
  uint32_t cmds_issued;    /* descriptors actually issued for the HW half */
  uint32_t eff_x100;       /* px per engine cycle, hundredths (same frame as eng_cyc) */
  uint32_t loop_us;        /* whole live iteration, smoothed (HUD + present included) */
  uint32_t loop_us_raw;
  uint32_t loop_min, loop_max;
  uint32_t eng_cyc_s;      /* engine cycles, smoothed like cpu_us/hw_us */
  uint32_t sub_us, sub_us_raw;   /* CPU -> descriptors issued */
  uint32_t wait_us, wait_us_raw; /* batch_end publish/fence + completion drain */
  uint32_t sync_us, sync_us_raw; /* CPU half's whole-D-cache write-back */
  uint32_t chk_bad;        /* frames where eng_cyc > hw wall (must stay 0) */
  uint32_t stalls;         /* ring_slot waits for a free slot, last HW half */
  uint32_t stall_us;       /* cycles spent in those waits */
  uint32_t flushes;        /* ring publishes (whole-D-cache flush), last HW half */
  uint32_t flush_us;       /* cycles spent in those publishes */
} BmLive;

static BmLive bm_live BM_DDR;

/* Toggling a half (or clearing) starts a fresh statistical window: MIN/MAX/N
   and every smoothed value must not mix a two-half frame with a one-half frame. */
static void bm_live_reset_stats(void) {
  BmLive *L = &bm_live;
  L->cpu_us = L->cpu_us_raw = L->hw_us = L->hw_us_raw = 0;
  L->eng_cyc = L->eng_cyc_s = L->eng_pct_x10 = L->eff_x100 = 0;
  L->sub_us = L->sub_us_raw = L->wait_us = L->wait_us_raw = 0;
  L->sync_us = L->sync_us_raw = 0;
  L->frm_min = L->frm_max = L->frames = 0;
  L->loop_us = 0; L->loop_min = L->loop_max = 0; L->chk_bad = 0;
  L->stalls = L->stall_us = L->flushes = L->flush_us = 0;
  ring_stalls = ring_flushes = ring_flush_ticks = 0; stage_eng[0] = 0;
  L->stop_seen = 0;   /* re-clear each buffer after a toggle */
}

static uint32_t bm_play_max_x(void) {
  uint32_t s = bm_live.rand_rect ? 16u : bm_live.size;
  return s < BM_PANEL_W ? BM_PANEL_W - s : 1u;
}
static uint32_t bm_play_max_y(void) {
  uint32_t s = bm_live.rand_rect ? 16u : bm_live.size;
  return s < BM_PLAY_H ? BM_PLAY_H - s : 1u;
}

static void bm_live_step(BmRect *r, uint32_t *dx, uint32_t *dy, uint32_t n) {
  int32_t mx = (int32_t)bm_play_max_x();
  int32_t my = (int32_t)bm_play_max_y();
  for (uint32_t i = 0; i < n; i++) {
    int32_t x = (int32_t)r[i].x + (int32_t)dx[i];
    int32_t y = (int32_t)r[i].y + (int32_t)dy[i];
    if (x < 0)  { x = 0;  dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (x > mx) { x = mx; dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (y < 0)  { y = 0;  dy[i] = (uint32_t)-((int32_t)dy[i]); }
    if (y > my) { y = my; dy[i] = (uint32_t)-((int32_t)dy[i]); }
    r[i].x = (uint16_t)x; r[i].y = (uint16_t)y;
  }
}

static BmRect bm_rect[BM_MAX_BLOCKS] BM_DDR;
static uint32_t bm_dx[BM_MAX_BLOCKS] BM_DDR;
static uint32_t bm_dy[BM_MAX_BLOCKS] BM_DDR;

/* Random-rectangle scene: every block gets its own w/h in [2,16]. Both halves
   read the same arrays, so the CPU and engine draw identical rectangles. */
static uint32_t bm_rect_seed;
static uint32_t bm_rect_rand(void) {
  bm_rect_seed ^= bm_rect_seed << 13;
  bm_rect_seed ^= bm_rect_seed >> 17;
  bm_rect_seed ^= bm_rect_seed << 5;
  return bm_rect_seed;
}
static void bm_make_rects(void) {
  BmLive *L = &bm_live;
  bm_rect_seed = 0x5eed1234u;
  for (uint32_t i = 0; i < L->blocks; i++) {
    bm_rect[i].w = (uint8_t)(2u + bm_rect_rand() % 15u);
    bm_rect[i].h = (uint8_t)(2u + bm_rect_rand() % 15u);
    if (bm_rect[i].x > BM_PANEL_W - 16u) bm_rect[i].x = BM_PANEL_W - 16u;
    if (bm_rect[i].y > BM_PLAY_H - 16u)  bm_rect[i].y = BM_PLAY_H - 16u;
  }
}


/* Tile the 64x64 texture across the panel: 5 columns, and as many 64-row bands
   as the play area needs. The last band is clipped, so the engine and the CPU
   draw exactly BM_PLAY_H rows (186 for the current layout) and the pixel count
   below is the same for both halves. */
#define BM_TILE_COLS 5u
#define BM_PIC_ROWS  ((BM_PLAY_H + 63u) / 64u)
#define BM_PIC_CMDS  (BM_TILE_COLS * BM_PIC_ROWS)

static uint32_t bm_pic_band_h(uint32_t ty) {
  uint32_t h = BM_PLAY_H - ty * 64u;
  return h > 64u ? 64u : h;
}

static uint32_t bm_pic_pixels(void) {
  uint32_t px = 0;
  for (uint32_t ty = 0; ty < BM_PIC_ROWS; ty++)
    px += BM_TILE_COLS * bm_pic_band_h(ty) * 64u;
  return px;
}

static void bm_live_picture_cpu(uint32_t fb, uint32_t src) {
  for (uint32_t ty = 0; ty < BM_PIC_ROWS; ty++) {
    uint32_t h = bm_pic_band_h(ty);
    for (uint32_t tx = 0; tx < BM_TILE_COLS; tx++)
      for (uint32_t y = 0; y < h; y++) {
        uint32_t py = BM_PLAY_Y0 + ty * 64u + y;
        for (uint32_t x = 0; x < 64u; x++)
          REG(fb + py * STRIDE + (tx * 64u + x) * 4u) =
              REG(src + y * 256u + x * 4u);
      }
  }
}

static void bm_live_picture_hw(uint32_t fb, uint32_t src) {
  for (uint32_t ty = 0; ty < BM_PIC_ROWS; ty++) {
    uint32_t h = bm_pic_band_h(ty);
    uint32_t py = BM_PLAY_Y0 + ty * 64u;
    for (uint32_t tx = 0; tx < BM_TILE_COLS; tx++)
      blit(OP_COPY, src, fb + py * STRIDE + (BM_PANEL_W + tx * 64u) * 4u,
           64, h, 256u, STRIDE, 0, 0, 0);
  }
}

static int bm_live_frame(uint32_t fb) {
  BmLive *L = &bm_live;
  uint32_t n = L->blocks;
  uint32_t t0, dt_cpu, dt_hw;
  uint32_t src = 0, use_pic = 0;

  /* Freeze the scene unless both halves run: a stopped half would otherwise
     keep its last picture while the other moves, breaking the identical-work
     premise. */
  if (L->run_cpu && L->run_hw) {
    bm_live_step(bm_rect, bm_dx, bm_dy, n);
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
    if (use_pic) px += bm_pic_pixels();                /* same rows both halves draw */
    if (L->rand_rect) {
      for (uint32_t i = 0; i < n; i++) px += (uint32_t)bm_rect[i].w * bm_rect[i].h;
    } else {
      px += n * L->size * L->size;
    }
    L->px_issued = px;
  }

  /* CPU panel: software raster into DDR, timed with write-back. */
  if (L->run_cpu) {
    t0 = tick();
    /* Background covers the play area only: the header, stat strip and footer
       are drawn afterwards and must not be painted over by the timed path. */
    bm_cpu_fill(fb + BM_PLAY_Y0 * STRIDE, BM_PANEL_W, BM_PLAY_H, 0xff05070cu);
    if (use_pic) bm_live_picture_cpu(fb, src);
    for (uint32_t i = 0; i < n; i++) {
      uint32_t w = L->rand_rect ? bm_rect[i].w : L->size;
      uint32_t h = L->rand_rect ? bm_rect[i].h : L->size;
      uint32_t x = bm_rect[i].x, y = bm_rect[i].y;
      if (x + w > BM_PANEL_W) x = BM_PANEL_W - w;
      if (y + h > BM_PLAY_H)  y = BM_PLAY_H - h;
      bm_cpu_fill(fb + (BM_PLAY_Y0 + y) * STRIDE + x * 4u, w, h, 0xffff8000u);
    }
    uint32_t s0 = tick();
    sync_cache();
    barrier();
    uint32_t s1 = tick();
    L->sync_us_raw = (s1 - s0) / 100u;
    dt_cpu = s1 - t0;
    L->cpu_us_raw = dt_cpu / 100u;
  } else {
    /* Stopped half: clear this panel once per scanout buffer (they rotate), so
       a running half is not slowed by a full-panel fill every frame. */
    unsigned bi = (fb == FB0) ? 0u : (fb == FB1) ? 1u : 2u;
    if (!(L->stop_seen & (1u << bi))) {
      bm_cpu_fill(fb + BM_PLAY_Y0 * STRIDE, BM_PANEL_W, BM_PLAY_H, 0xff101820u);
      L->stop_seen |= 1u << bi;
    }
    L->cpu_us_raw = 0;
    L->sync_us_raw = 0;
  }

  /* HW panel: engine fills, batched then fenced. The engine cycle counter is
     read straight from B(0x60): eng_cycles is advanced by blit_fence() through a
     shared baseline and interleaves badly with our own sampling. */
  if (L->run_hw) {
    uint32_t done_before = B(0x64);
    uint32_t cmd_before = blit_cmds;
    uint32_t st0 = ring_stalls, fl0 = ring_flushes;
    uint32_t ft0 = ring_flush_ticks, sg0 = stage_eng[0];
    L->eng_cyc = B(0x60);
    t0 = tick();
    blit_batch_begin();
    blit(OP_FILL, 0, fb + BM_PLAY_Y0 * STRIDE + BM_PANEL_W * 4u, BM_PANEL_W, BM_PLAY_H,
         4u, STRIDE, 0xff05070cu, 0, 0);
    if (use_pic) bm_live_picture_hw(fb, src);
    for (uint32_t i = 0; i < n; i++) {
      uint32_t w = L->rand_rect ? bm_rect[i].w : L->size;
      uint32_t h = L->rand_rect ? bm_rect[i].h : L->size;
      uint32_t x = bm_rect[i].x, y = bm_rect[i].y;
      if (x + w > BM_PANEL_W) x = BM_PANEL_W - w;
      if (y + h > BM_PLAY_H)  y = BM_PLAY_H - h;
      blit(OP_FILL, 0, fb + (BM_PLAY_Y0 + y) * STRIDE + (BM_PANEL_W + x) * 4u,
           w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
    }
    uint32_t t_issue = tick();
    L->stalls = ring_stalls - st0;
    L->stall_us = (stage_eng[0] - sg0) / 100u;
    L->flushes = ring_flushes - fl0;
    L->flush_us = (ring_flush_ticks - ft0) / 100u;
    blit_batch_end();
    /* blit_batch_end() only proves the queue is idle; the fetcher may not have
       picked up the tail yet. Wait for the completion counter so dt_hw and the
       engine share cover every descriptor, exactly like the scan probes. */
    bm_hw_drain(done_before, blit_cmds - cmd_before);
    uint32_t t_done = tick();
    dt_hw = t_done - t0;
    L->eng_cyc = B(0x60) - L->eng_cyc;      /* cycles spent in this HW half */
    L->cmds_issued = blit_cmds - cmd_before;
    L->sub_us_raw = (t_issue - t0) / 100u;
    L->wait_us_raw = (t_done - t_issue) / 100u;
    L->hw_us_raw = dt_hw / 100u;
    if ((uint32_t)L->eng_cyc > dt_hw) L->chk_bad++;
  } else {
    /* Stopped half: clear the panel once per buffer; no descriptors, no engine. */
    unsigned bi = (fb == FB0) ? 0u : (fb == FB1) ? 1u : 2u;
    if (!(L->stop_seen & (1u << bi))) {
      bm_cpu_fill(fb + BM_PLAY_Y0 * STRIDE + BM_PANEL_W * 4u,
                  BM_PANEL_W, BM_PLAY_H, 0xff101820u);
      L->stop_seen |= 1u << bi;
    }
    L->hw_us_raw = 0;
    L->eng_cyc = 0;
    L->cmds_issued = 0;
    L->sub_us_raw = 0;
    L->wait_us_raw = 0;
  }

  uint32_t frm = (L->run_cpu ? L->cpu_us_raw : 0u) +
                 (L->run_hw ? L->hw_us_raw : 0u);
  if (!L->frames) {
    L->cpu_us = L->run_cpu ? L->cpu_us_raw : 0u;
    L->hw_us = L->run_hw ? L->hw_us_raw : 0u;
    L->eng_cyc_s = L->run_hw ? L->eng_cyc : 0u;
    L->sub_us = L->run_hw ? L->sub_us_raw : 0u;
    L->wait_us = L->run_hw ? L->wait_us_raw : 0u;
    L->sync_us = L->run_cpu ? L->sync_us_raw : 0u;
    L->frm_min = L->frm_max = frm;
  } else {
    if (L->run_cpu) {
      L->cpu_us = (L->cpu_us * 7u + L->cpu_us_raw) / 8u;
      L->sync_us = (L->sync_us * 7u + L->sync_us_raw) / 8u;
    } else {
      L->cpu_us = L->sync_us = 0;
    }
    if (L->run_hw) {
      L->hw_us = (L->hw_us * 7u + L->hw_us_raw) / 8u;
      L->eng_cyc_s = (L->eng_cyc_s * 7u + L->eng_cyc) / 8u;
      L->sub_us = (L->sub_us * 7u + L->sub_us_raw) / 8u;
      L->wait_us = (L->wait_us * 7u + L->wait_us_raw) / 8u;
    } else {
      L->hw_us = L->eng_cyc_s = L->sub_us = L->wait_us = 0;
    }
    if (frm < L->frm_min) L->frm_min = frm;
    if (frm > L->frm_max) L->frm_max = frm;
  }
  /* ENG and EFF use the SAME smoothed basis as the TIME they are printed next
     to: pct = eng_cyc_s / hw_us, eff = px / eng_cyc_s. Mixing a raw engine
     count with a smoothed wall time made the strip impossible to cross-check. */
  L->eng_pct_x10 = L->run_hw
      ? (uint32_t)(((uint64_t)L->eng_cyc_s * 10000u) /
                   ((uint64_t)(L->hw_us ? L->hw_us : 1u) * 1000u)) : 0u;
  L->eff_x100 = (L->run_hw && L->eng_cyc_s)
      ? (uint32_t)(((uint64_t)L->px_issued * 100u) / L->eng_cyc_s) : 0u;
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
                                uint32_t pct_x10, uint32_t cmds, uint32_t eff_x100,
                                uint32_t sub_us, uint32_t wait_us, uint32_t sync_us,
                                int stopped) {
  char line[48], *p;
  int x0 = right ? (int)BM_PANEL_W + 8 : 8;
  int sy = (int)(H - BM_FOOT_H - BM_STRIP_H);
  (void)sy;

  if (stopped) {
    /* A stopped half has no valid timing; show dashes instead of stale values. */
    draw_text_raw(fb, x0, sy + 2, right ? "HW TIME --" : "CPU TIME --", 0xff64748bu);
    draw_text_raw(fb, x0, sy + 16, "EST FPS --", 0xff64748bu);
    draw_text_raw(fb, x0, sy + 30, "RATE --", 0xff64748bu);
    if (right) draw_text_raw(fb, x0, sy + 44, "EFF --", 0xff64748bu);
    draw_text_raw(fb, x0 + 150, sy + 2, "ENG --", 0xff64748bu);
    draw_text_raw(fb, x0 + 150, sy + 16, "CMDS --", 0xff64748bu);
    draw_text_raw(fb, x0 + 150, sy + 30, right ? "SUB --" : "SYNC --", 0xff64748bu);
    draw_text_raw(fb, x0 + 150, sy + 44, "WAIT --", 0xff64748bu);
    return;
  }

  p = bm_put(line, right ? "HW TIME " : "CPU TIME ");
  p = bm_fix(p, BM_MS_X100(us), 2);
  p = bm_put(p, "ms");
  *p = 0;
  draw_text_raw(fb, x0, sy + 2, line, 0xffe2e8f0u);

  p = bm_put(line, "EST FPS ");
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
     was busy. Computed from THIS frame's raw eng_cyc and px_issued, so the
     number on screen and the bottleneck verdict can never drift apart. */
  if (right) {
    p = bm_put(line, "EFF ");
    if (eff_x100) {
      p = bm_fix(p, eff_x100, 2);
      p = bm_put(p, " px/clk");
    } else {
      p = bm_put(p, "--");
    }
    *p = 0;
    /* Bottom line of the HW strip; the strip is 58 px tall (title row excluded),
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
  p = bm_fix(p, cmds, 0);
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 16, line, 0xff64748bu);

  /* Where the half's wall time goes. HW: issue vs batch_end/drain. CPU: the
     whole-D-cache write-back separated from the pixel writes. */
  p = bm_put(line, right ? "SUB  " : "SYNC ");
  p = bm_fix(p, BM_MS_X100(right ? sub_us : sync_us), 2);
  p = bm_put(p, "ms");
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 30, line, 0xff64748bu);

  p = bm_put(line, right ? "WAIT " : "WAIT --");
  if (right) {
    p = bm_fix(p, BM_MS_X100(wait_us), 2);
    p = bm_put(p, "ms");
  }
  *p = 0;
  draw_text_raw(fb, x0 + 150, sy + 44, line, 0xff64748bu);
}

static void bm_live_draw_hud(uint32_t fb) {
  char line[80], *p;
  int any = bm_live.run_cpu || bm_live.run_hw;
  uint32_t cpu_us = bm_live.run_cpu ? bm_live.cpu_us : 0;
  uint32_t hw_us = bm_live.run_hw ? bm_live.hw_us : 0;
  uint32_t tot = cpu_us + hw_us;
  uint32_t ui_done = B(0x64), ui_cmds = blit_cmds;

  bm_live_band(fb);

  draw_text_raw(fb, 6, 4, any ? "LIVE" : "PAUSE",
           any ? 0xff4ade80u : 0xfff87171u);
  p = bm_put(line, "C");
  p = bm_put(p, bm_live.run_cpu ? "+" : "-");
  p = bm_put(p, " H");
  p = bm_put(p, bm_live.run_hw ? "+" : "-");
  *p = 0;
  draw_text_raw(fb, 56, 4, line, 0xff94a3b8u);

  p = bm_put(line, "BLK");
  p = bm_fix(p, bm_live.blocks, 0);
  p = bm_put(p, "  SZ");
  if (bm_live.rand_rect) p = bm_put(p, "RND");
  else p = bm_fix(p, bm_live.size, 0);
  p = bm_put(p, "  IMG");
  p = bm_fix(p, bm_live.images, 0);
  p = bm_put(p, "  PER");
  p = bm_fix(p, bm_live.period, 0);
  *p = 0;
  draw_text_raw(fb, 110, 4, line, 0xff94a3b8u);

  p = bm_put(line, "HALVES ");
  if (any) {
    p = bm_fix(p, BM_MS_X100(tot), 2);
    p = bm_put(p, "ms  ");
    p = bm_fix(p, BM_FPS_X10(tot), 1);
    p = bm_put(p, "fps");
  } else {
    p = bm_put(p, "--");
  }
  *p = 0;
  draw_text_raw(fb, 6, 20, line, 0xffffffffu);

  p = bm_put(line, "SPEEDUP ");
  if (bm_live.run_cpu && bm_live.run_hw && hw_us && cpu_us) {
    p = bm_fix(p, (cpu_us * 100u) / hw_us, 2);
    p = bm_put(p, "x");
  } else {
    p = bm_put(p, "--");
  }
  p = bm_put(p, "   CPU/HW");
  *p = 0;
  draw_text_raw(fb, 6, 36, line, 0xff4ade80u);

  p = bm_put(line, "MIN ");
  if (any) { p = bm_fix(p, BM_MS_X100(bm_live.frm_min), 2); p = bm_put(p, "ms"); }
  else p = bm_put(p, "--");
  p = bm_put(p, "   MAX ");
  if (any) { p = bm_fix(p, BM_MS_X100(bm_live.frm_max), 2); p = bm_put(p, "ms"); }
  else p = bm_put(p, "--");
  p = bm_put(p, "   N ");
  p = bm_fix(p, bm_live.frames, 0);
  *p = 0;
  draw_text_raw(fb, 6, 52, line, 0xffcbd5e1u);

  /* Bottleneck verdict, computed from the same smoothed value the HW strip
     shows. eng_cyc is cycles (10 ns); hw_us is microseconds.
       share_x10 = cycles*10ns / (us*1000ns) * 1000  -> tenths of a percent
     Short labels, placed with a right margin that fits the 8 px ASCII font. */
  {
    uint32_t cmds = bm_live.cmds_issued;        /* true descriptor count */
    uint32_t share_x10 = bm_live.eng_pct_x10;   /* same value the strip shows */
    uint32_t eff_x100 = bm_live.eff_x100;       /* same value the strip shows */
    const char *verdict;
    uint32_t vcol;
    if (!bm_live.run_hw) {
      verdict = bm_live.run_cpu ? "CPU" : "--";
      vcol = 0xff64748bu;
    }
    else if (share_x10 >= 700u) {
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
  if (bm_live.run_cpu) {
    p = bm_fix(p, BM_MS_X100(bm_live.cpu_us_raw), 2);
    p = bm_put(p, "ms");
  } else p = bm_put(p, "--");
  p = bm_put(p, "  hw ");
  if (bm_live.run_hw) {
    p = bm_fix(p, BM_MS_X100(bm_live.hw_us_raw), 2);
    p = bm_put(p, "ms");
  } else p = bm_put(p, "--");
  p = bm_put(p, "  eng ");
  if (bm_live.run_hw) {
    p = bm_fix(p, BM_MS_X100(bm_live.eng_cyc / 100u), 2);   /* cycles -> ms */
    p = bm_put(p, "ms");
  } else p = bm_put(p, "--");
  *p = 0;
  draw_text_raw(fb, 6, 68, line, 0xff64748bu);

  /* Panel titles moved into the strips (CPU TIME / HW TIME); this frees the
     header row for LOOP, which draw_text_raw's +4 top padding would otherwise
     push into the play area at BM_PLAY_Y0. */
  p = bm_put(line, "LOOP ");
  p = bm_fix(p, BM_MS_X100(bm_live.loop_us), 2);
  p = bm_put(p, "ms  ");
  p = bm_fix(p, BM_FPS_X10(bm_live.loop_us), 1);
  p = bm_put(p, "fps  MIN ");
  p = bm_fix(p, BM_MS_X100(bm_live.loop_min), 2);
  p = bm_put(p, " MAX ");
  p = bm_fix(p, BM_MS_X100(bm_live.loop_max), 2);
  *p = 0;
  draw_text_raw(fb, 6, 76, line, 0xff94a3b8u);
  /* Measurement-discipline indicator: with the completion drain this must stay
     OK (engine busy <= the half's wall time) on every frame. */
  if (bm_live.run_hw)
    draw_text_raw(fb, 430, 76, bm_live.chk_bad ? "CHK BAD" : "CHK OK",
                  bm_live.chk_bad ? 0xfff87171u : 0xff4ade80u);
  else
    draw_text_raw(fb, 430, 76, "CHK --", 0xff64748bu);
  bm_live_panel_stats(fb, 0, cpu_us, 0u, 0u, 0u, 0u, 0u, bm_live.sync_us,
                      !bm_live.run_cpu);
  bm_live_panel_stats(fb, 1, hw_us, bm_live.eng_pct_x10, bm_live.cmds_issued,
                      bm_live.eff_x100, bm_live.sub_us, bm_live.wait_us, 0u,
                      !bm_live.run_hw);

  /* draw_text_raw pads 4 rows at the top: y=338 paints rows 342..348 and y=348
     paints 352..358, keeping both footer lines inside the 336..359 band. */
  draw_text_raw(fb, 6, H - 22,
           "A CPU  B HW  C CLR  R RND  UP/DN BLK  L/R SZ  Y IMG  START EXIT",
           0xff94a3b8u);
  draw_text_raw(fb, 6, H - 12,
           "HALVES=cpu+hw  LOOP=iteration  ENG=busy/TIME  EFF=px/engcyc  RATE=px/T",
           0xff64748bu);
  ui_end();
  /* Drain the HUD/UI tail before the next frame's HW half. ui_end() fences the
     queue, but the fetcher may still have UI descriptors in flight; without this
     wait they would be counted as part of the next frame's commands. */
  bm_hw_drain(ui_done, blit_cmds - ui_cmds);
}

/* M8: ring back-pressure. With a shallow software ring the producer must wait
   for the fetcher before every descriptor, so this measures the cost of a slot
   wait that actually happens. Depth and publish are lowered together: if
   publish > depth the tail is never raised for a full round and ring_slot()
   blocks forever (the deadlock recorded in AGENTS.md). */
static void bm_probe_backpressure(void) {
  extern uint32_t ring_sw_slots, ring_publish;
  static const uint32_t depths[] = { 4u, 8u, 16u, 64u };
  uint32_t saved_slots = ring_sw_slots, saved_pub = ring_publish;

  for (unsigned di = 0; di < sizeof(depths) / sizeof(depths[0]); di++) {
    uint32_t d = depths[di];
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];
    uint32_t stall0;

    ring_sw_slots = d;
    ring_publish = d;                 /* publish every `d` so the tail advances */
    blit_fence();
    for (unsigned w = 0; w < BM_WARMUP; w++) {
      blit_batch_begin();
      for (uint32_t k = 0; k < 240u; k++)
        blit(OP_FILL, 0, BM_DST + (k & 63u) * 4u, 1, 1, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
    }
    blit_fence();
    uint32_t e0 = B(0x60);
    stall0 = ring_stalls;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t k = 0; k < 240u; k++)
        blit(OP_FILL, 0, BM_DST + (k & 63u) * 4u, 1, 1, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;                       /* submit only */
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;
    p.cmds = 240u;
    p.stalls = (ring_stalls - stall0) / BM_REPS;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    p.sub_min = subs[0];
    puts_("\r\nBM q_bp");
    bm_field(" depth=", d);
    bm_field(" n=", p.cmds);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" st#=", p.stalls);
    bm_field(" fl=", p.flags);
    uart_service();
  }
  ring_sw_slots = saved_slots;
  ring_publish = saved_pub;
  blit_fence();
}

/* Narrow-width cost: Kit's command histogram (measured, per frame) is
      <=8:44  9-16:53  17-32:1  33-64:14  65-128:2  >=129:6
   i.e. 76% of its commands are 16 px wide or narrower. The q_shape/q_rows
   sweeps only covered widths >= 32, so this probe fills the gap: same sprite
   size at several widths, enough repetitions that the per-command cost is
   measured by differencing two counts (n=1 vs n=64) rather than by relying on
   single-command timing noise. */
static void bm_probe_narrow(void) {
  static const uint16_t dims[][3] = {
    /* w, h, count */
    {  8,  8, 64 }, { 16, 16, 64 }, { 32, 32, 64 }, { 64, 64, 16 }, { 128, 128, 4 }
  };
  for (unsigned i = 0; i < sizeof(dims) / sizeof(dims[0]); i++) {
    uint32_t w = dims[i][0], h = dims[i][1], n = dims[i][2];
    BmPoint p = {0};
    uint32_t samples[BM_REPS];

    blit_fence();
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      for (uint32_t c = 0; c < n; c++) {
        uint32_t cols = BM_PANEL_W / (w + 1u); if (!cols) cols = 1;
        uint32_t gx = (c % cols) * (w + 1u);
        uint32_t gy = (c / cols) * (h + 1u);
        if (gy + h > BM_PLAY_H) gy = BM_PLAY_H - h;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE,
             0xffff8000u, 0, 0);
      }
      blit_batch_end();
    }
    blit_fence();
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t c = 0; c < n; c++) {
        uint32_t cols = BM_PANEL_W / (w + 1u); if (!cols) cols = 1;
        uint32_t gx = (c % cols) * (w + 1u);
        uint32_t gy = (c / cols) * (h + 1u);
        if (gy + h > BM_PLAY_H) gy = BM_PLAY_H - h;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE,
             0xffff8000u, 0, 0);
      }
      blit_batch_end();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      samples[r] = tick() - t0;
    }
    p.eng = (B(0x60) - e0) / BM_REPS;
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.pixels = n * w * h;
    p.flags = 1u;
    bm_sort(samples, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    puts_("\r\nBM q_narrow");
    bm_field(" w=", w);
    bm_field(" h=", h);
    bm_field(" n=", p.cmds);
    bm_field(" px=", p.pixels);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* Shape sweep: SAME pixel count, different rectangle aspect. This decides
   whether engine cost depends only on pixel count (area model) or also on the
   row geometry (row model). 16384 px in five shapes, single descriptor each. */
static void bm_probe_shape(void) {
  static const uint16_t dims[][2] = {
    { 128, 128 }, { 256, 64 }, { 128, 64 }, { 256, 32 }, { 64, 128 }
  };
  for (unsigned i = 0; i < sizeof(dims) / sizeof(dims[0]); i++) {
    uint32_t w = dims[i][0], h = dims[i][1];
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];

    blit_fence();
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      blit(OP_FILL, 0, BM_DST, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
    }
    blit_fence();
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      blit(OP_FILL, 0, BM_DST, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    p.sub_min = subs[0];
    puts_("\r\nBM q_shape");
    bm_field(" w=", w);
    bm_field(" h=", h);
    bm_field(" n=", p.cmds);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* Fill-height sweep at a fixed width: isolates the per-row cost from the
   per-pixel cost. w=256 fixed, h = 8..192 -> px grows linearly with rows, so a
   pure-area model predicts a straight line through the origin. */
static void bm_probe_rows(void) {
  static const uint16_t hs[] = { 8, 16, 32, 64, 96, 128, 192 };
  for (unsigned i = 0; i < sizeof(hs) / sizeof(hs[0]); i++) {
    uint32_t w = 256, h = hs[i];
    BmPoint p = {0};
    uint32_t samples[BM_REPS];

    blit_fence();
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      blit(OP_FILL, 0, BM_DST, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
    }
    blit_fence();
    uint32_t e0 = B(0x60);
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();
      uint32_t done_before = B(0x64);
      uint32_t t0 = tick();
      blit_batch_begin();
      blit(OP_FILL, 0, BM_DST, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
      bm_hw_drain(done_before, 1u);
      samples[r] = tick() - t0;
    }
    p.eng = (B(0x60) - e0) / BM_REPS;
    p.flags = 1u;
    bm_sort(samples, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    puts_("\r\nBM q_rows");
    bm_field(" w=", w);
    bm_field(" h=", h);
    bm_field(" px=", w * h);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* ============================ P-series probes ============================
   Closes the questions the M-series left open. Each block states the question,
   the probe that answers it, and what result would falsify the current guess. */

/* P9/P2: zero-command baseline. A batch with no commands still runs
   blit_batch_begin/end, so its cost is the floor every measurement contains.
   It also gives the fixed part of ring_commit (the publish check runs even at
   n=0? no - n=0 means no commit calls at all, so this is the pure wrapper). */
static void bm_p_zero(void) {
  uint32_t samples[BM_REPS];
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    blit_batch_begin();
    blit_batch_end();
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM q_zero");
  bm_field(" n=", 0u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 1u);
  uart_service();
}

/* P2: ring_slot() + the 11 descriptor stores, WITHOUT ring_commit. This reuses
   the same slot repeatedly (r_submitted never advances), which is harmless for
   timing and is the only way to separate "reserve + store" from "commit".
   full blit() = 264 cyc/item. If (this) is close to 264, ring_commit is cheap
   and the gap lies elsewhere. */
static void bm_p_emit_nocommit(void) {
  uint32_t samples[BM_REPS];
  extern uint32_t *blit_ring_slot_raw(void);
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    for (uint32_t i = 0; i < 240u; i++) {
      uint32_t *d = blit_ring_slot_raw();
      uint32_t v = i;
      d[0]=1u; d[1]=v; d[2]=BM_DST; d[3]=1u; d[4]=1u;
      d[5]=STRIDE; d[6]=STRIDE; d[7]=0xffff8000u; d[8]=0u; d[9]=0u; d[10]=32u;
    }
    samples[r] = tick() - t0;
  }
  uint32_t t_min = samples[0];
  for (unsigned r = 1; r < BM_REPS; r++) if (samples[r] < t_min) t_min = samples[r];
  puts_("\r\nBM q_emit_nc");
  bm_field(" n=", 240u);
  bm_field(" t_min=", t_min);
  bm_field(" fl=", 1u);
  uart_service();
}

/* P4: sp_flush weak-call cost. ring_slot() calls it unconditionally through a
   weak reference. The stock build links an empty body, so this measures what an
   unconditional call into DDR code costs on this core. */
static void bm_p_spflush(void) {
  extern void sp_flush(void) __attribute__((weak));
  uint32_t samples[BM_REPS];
  if (!sp_flush) { puts_("\r\nBM q_spflush n=0 t_min=0 fl=4"); uart_service(); return; }
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    for (uint32_t i = 0; i < 240u; i++) sp_flush();
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM q_spflush");
  bm_field(" n=", 240u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 1u);
  uart_service();
}

/* P1: eng-vs-wall consistency. The M-series printed one case where the engine
   busy total exceeded the wall time for the same batch, which is physically
   impossible. Re-run a single big COPY and print wall min/med/max AND the engine
   delta per repetition, so the two are compared on the same basis.
   Three repetitions are printed individually to expose any carry-over. */
static void bm_p_engcheck(void) {
  uint32_t wall[BM_REPS], engs[BM_REPS];

  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t done_before = B(0x64);
    uint32_t e0 = B(0x60);
    uint32_t cmd0 = blit_cmds;
    uint32_t t0 = tick();
    blit_batch_begin();
    blit(OP_COPY, BM_TEX, BM_DST, 320, 128, 1280u, STRIDE, 0, 0, 0);
    blit_batch_end();
    uint32_t done_after = B(0x64);
    bm_hw_drain(done_before, blit_cmds - cmd0);
    /* Timestamp AFTER the drain: blit_batch_end() can return before the engine
       has started, so stopping the clock there measures submission only. */
    wall[r] = tick() - t0;
    engs[r] = B(0x60) - e0;
    /* Record the raw counters so an impossible value can be attributed. */
    if (r == 0) {
      puts_("\r\nBM q_diag");
      bm_field(" cmds=", blit_cmds - cmd0);
      bm_field(" done0=", done_before);
      bm_field(" done1=", done_after);
      bm_field(" e0=", e0);
      bm_field(" e1=", B(0x60));
      bm_field(" st58=", B(0x58));
      bm_field(" fl=", 1u);
      uart_service();
    }
  }
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    puts_("\r\nBM q_engcheck");
    bm_field(" i=", r);
    bm_field(" wall=", wall[r]);
    bm_field(" eng=", engs[r]);
    bm_field(" fl=", 1u);
    uart_service();
  }
}

/* P3: row-width mechanism. Same pixel count, same descriptor count, only the
   row width changes. If the cost is per-row AXI overhead, time must scale with
   the NUMBER OF ROWS; if it scales with pixels alone it does not. The fit below
   is printed raw so the mechanism can be checked arithmetically.

   16384 px per command, 4 commands, widths 512/256/128/64/32 -> rows 8/16/32/64/128. */
static void bm_p_rowwidth2(void) {
  static const uint16_t wl[] = { 512, 256, 128, 64, 32 };
  for (unsigned i = 0; i < sizeof(wl) / sizeof(wl[0]); i++) {
    uint32_t w = wl[i];
    uint32_t h = 16384u / w;
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];

    blit_fence();   /* isolate from the previous case */
    if (h < 1u) continue;
    blit_fence();   /* isolate from the previous case */
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      for (uint32_t c = 0; c < 4u; c++) {
        /* 2x2 grid: y from the vertical slot, x from the horizontal slot, so a
           64-wide 256-row command still fits the 320x186 panel. */
        uint32_t gx = (c & 1u) * (w + 2u);
        uint32_t gy = (c >> 1) * ((h > 90u) ? 91u : (h + 1u));
        if (gx + w > BM_PANEL_W) gx = 0;
        if (gy + h > BM_PLAY_H) gy = 0;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      }
      blit_batch_end();
    }
    blit_sample();
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t c = 0; c < 4u; c++) {
        /* 2x2 grid: y from the vertical slot, x from the horizontal slot, so a
           64-wide 256-row command still fits the 320x186 panel. */
        uint32_t gx = (c & 1u) * (w + 2u);
        uint32_t gy = (c >> 1) * ((h > 90u) ? 91u : (h + 1u));
        if (gx + w > BM_PANEL_W) gx = 0;
        if (gy + h > BM_PLAY_H) gy = 0;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      }
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    p.sub_min = subs[0];
    puts_("\r\nBM q_roww");
    bm_field(" w=", w);
    bm_field(" rows=", h);
    bm_field(" n=", p.cmds);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* P6: does merging small sprites into wide strips actually help? Same total
   pixels (16384), same op, only the decomposition changes:
     64 x 16x16   (a Kit-like enemy pass)
      4 x 64x64
      1 x 512x32
   This is the concrete "should Kit batch its draws" question. */
static void bm_p_merge(void) {
  struct { uint32_t w, h, n; const char *tag; } cs[] = {
    {  16,  16, 64, "g_16x64" },
    {  64,  64,  4, "g_64x4"  },
    { 256,  64,  1, "g_256x1" },
    { 512,  32,  1, "g_512x1" },
  };
  for (unsigned i = 0; i < sizeof(cs) / sizeof(cs[0]); i++) {
    uint32_t w = cs[i].w, h = cs[i].h, n = cs[i].n;
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];

    blit_fence();   /* isolate from the previous case */
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      for (uint32_t c = 0; c < n; c++) {
        /* Real grid: `cols` per row, spaced by the sprite size, rows spaced
           likewise. Non-overlapping and spread over the panel, like a game. */
        uint32_t cols = BM_PANEL_W / (w + 1u);
        if (!cols) cols = 1;
        uint32_t gx = (c % cols) * (w + 1u);
        uint32_t gy = (c / cols) * (h + 1u);
        if (gx + w > BM_PANEL_W) gx = BM_PANEL_W - w;
        if (gy + h > BM_PLAY_H) gy = BM_PLAY_H - h;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      }
      blit_batch_end();
    }
    blit_sample();
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t c = 0; c < n; c++) {
        uint32_t cols = BM_PANEL_W / (w + 1u);
        if (!cols) cols = 1;
        uint32_t gx = (c % cols) * (w + 1u);
        uint32_t gy = (c / cols) * (h + 1u);
        if (gx + w > BM_PANEL_W) gx = BM_PANEL_W - w;
        if (gy + h > BM_PLAY_H) gy = BM_PLAY_H - h;
        blit(OP_FILL, 0, BM_DST + gy * STRIDE + gx * 4u, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      }
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u];
    p.sub_min = subs[0];
    puts_("\r\nBM ");
    puts_(cs[i].tag);
    bm_field(" n=", p.cmds);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* ============================ M-series probes ============================
   One probe per open question. Every number printed below is measured on this
   board; nothing here is derived from a model. */

/* M1/M3: instruction-count calibration plus 11-vs-20 store comparison.
   `k_cpi` runs a fixed, unrolled body of 10 independent adds so the cycles per
   instruction of this core can be established; the store probes are then
   interpretable as "N instructions" rather than "some memory magic". */
static uint32_t bm_cpi_body(uint32_t seed) {
  /* 10 independent adds, no memory, no branches inside the body. */
  uint32_t a = seed, b2 = seed + 1, c = seed + 2, d = seed + 3, e = seed + 4;
  a += 1; b2 += 2; c += 3; d += 4; e += 5;
  a ^= b2; b2 ^= c; c ^= d; d ^= e; e ^= a;
  return a + b2 + c + d + e;
}

static void bm_probe_cpi(void) {
  uint32_t samples[BM_REPS];
  volatile uint32_t sink = 0;
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    uint32_t acc = 0;
    for (uint32_t i = 0; i < 240u; i++) acc += bm_cpi_body(i);
    sink = acc;
    samples[r] = tick() - t0;
  }
  (void)sink;
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_cpi");
  bm_field(" n=", 240u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();
}

/* 20 stores per descriptor, to compare against the 11-store path. */
static uint32_t bm_store20(uint32_t base, uint32_t stride, uint32_t n, uint32_t phase) {
  uint32_t t0 = tick();
  for (uint32_t i = 0; i < n; i++) {
    volatile uint32_t *d = (volatile uint32_t *)(uintptr_t)(base + (i & 63u) * stride);
    uint32_t v = phase + i;
    d[0]=1u; d[1]=v; d[2]=base; d[3]=1u; d[4]=1u; d[5]=STRIDE; d[6]=STRIDE;
    d[7]=0xffff8000u; d[8]=0u; d[9]=0u; d[10]=32u;
    d[11]=0u; d[12]=0u; d[13]=0u; d[14]=0u; d[15]=0u;
    d[16]=0u; d[17]=0u; d[18]=0u; d[19]=0u;
  }
  return tick() - t0;
}

static void bm_probe_st20(void) {
  uint32_t samples[BM_REPS];
  /* 64 slots x 1 KiB stays inside the 9 x 16 KiB texture scratch. Using the
     old 4 KiB stride put slot 63 at BM_TEX+0x3F000 = 0x801000, i.e. four bytes
     past the DMA window, and overwrote the application image with descriptor
     data. That surfaced as an illegal-instruction trap the next time the
     clobbered function ran. */
  (void)bm_store20(BM_TEX, 1024u, 64u, 0u);       /* warm */
  for (unsigned r = 0; r < BM_REPS; r++)
    samples[r] = bm_store20(BM_TEX, 1024u, 240u, (uint32_t)r);
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_st20");
  bm_field(" n=", 240u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();
}

/* M7: whole-D-cache flush cost, standalone. */
static void bm_probe_sync(void) {
  uint32_t samples[BM_REPS];
  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    sync_cache(); barrier();
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_sync1");
  bm_field(" n=", 1u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();

  for (unsigned r = 0; r < BM_REPS; r++) {
    blit_fence();   /* untimed: drain the previous repetition */
    uint32_t t0 = tick();
    for (uint32_t k = 0; k < 16u; k++) { sync_cache(); barrier(); }
    samples[r] = tick() - t0;
  }
  bm_sort(samples, BM_REPS);
  puts_("\r\nBM k_sync16");
  bm_field(" n=", 16u);
  bm_field(" t_min=", samples[0]);
  bm_field(" fl=", 4u);
  uart_service();
}

/* M4b: same pixel count, same descriptor count, different row width.
   8 descriptors x 2048 px each, issued through the normal ring path.
   If engine time tracks bytes-per-row (burst size) rather than pixels, the
   narrow shapes must be slower. */
static void bm_probe_rowwidth(void) {
  static const uint16_t dims[][2] = {
    { 256, 8 }, { 128, 16 }, { 64, 32 }, { 32, 64 }
  };
  for (unsigned i = 0; i < sizeof(dims) / sizeof(dims[0]); i++) {
    uint32_t w = dims[i][0], h = dims[i][1];
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];

    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      for (uint32_t k2 = 0; k2 < 8u; k2++)
        blit(OP_FILL, 0, BM_DST + k2 * (h + 1u) * STRIDE, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
    }
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      for (uint32_t k2 = 0; k2 < 8u; k2++)
        blit(OP_FILL, 0, BM_DST + k2 * (h + 1u) * STRIDE, w, h, 4u, STRIDE, 0xffff8000u, 0, 0);
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.pixels = 8u * w * h;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u]; p.t_max = samples[BM_REPS - 1u];
    p.sub_min = subs[0];
    puts_("\r\nBM r_width");
    bm_field(" w=", w);
    bm_field(" h=", h);
    bm_field(" n=", p.cmds);
    bm_field(" px=", p.pixels);
    bm_field(" t_min=", p.t_min);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* M5: the live scene's picture cost, with the SAME pixel count but a different
   number of descriptors. 10 tiles of 64x64 = 40960 px; one 320x128 copy is also
   40960 px. If per-descriptor overhead dominates, the 10-tile form is slower by
   the same margin measured in d_copy; if bandwidth dominates, both are equal. */
static void bm_probe_picture(void) {
  struct { uint32_t w, h, n, rows; const char *tag; } cases[] = {
    {  64,  64, 10, 1, "p_tiles10" },   /* 10 x 64x64  = 40960 px */
    { 320, 128,  1, 1, "p_big1"    },   /* 1 x 320x128 = 40960 px */
    { 320, 128,  2, 1, "p_big2"    },   /* same, split into 2 stripes */
    { 320, 128,  10,1, "p_big10"   },   /* same, split into 10 stripes */
  };
  for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS];
    uint32_t w = cases[i].w, h = cases[i].h, n = cases[i].n;

    blit_fence();   /* isolate from the previous case */
    for (unsigned k = 0; k < BM_WARMUP; k++) {
      blit_batch_begin();
      if (n == 10u && w == 64u) {
        for (uint32_t t = 0; t < 10u; t++)
          blit(OP_COPY, BM_TEX, BM_DST + (t / 5u) * 64u * STRIDE + (t % 5u) * 64u * 4u,
               64, 64, 256u, STRIDE, 0, 0, 0);
      } else {
        uint32_t rh = h / n; if (!rh) rh = 1;
        for (uint32_t s = 0; s < n; s++)
          /* ss must be >= w*4 (blit_dma CHECK). The source window is just
             scratch for timing, so a per-case stride is fine. */
          blit(OP_COPY, BM_TEX, BM_DST + s * rh * STRIDE, w, rh, w * 4u, STRIDE, 0, 0, 0);
      }
      blit_batch_end();
    }
    uint32_t e0 = B(0x60), c0 = blit_cmds;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      uint32_t done_before = B(0x64), cmd_before = blit_cmds;
      uint32_t t0 = tick();
      blit_batch_begin();
      if (n == 10u && w == 64u) {
        for (uint32_t t = 0; t < 10u; t++)
          blit(OP_COPY, BM_TEX, BM_DST + (t / 5u) * 64u * STRIDE + (t % 5u) * 64u * 4u,
               64, 64, 256u, STRIDE, 0, 0, 0);
      } else {
        uint32_t rh = h / n; if (!rh) rh = 1;
        for (uint32_t s = 0; s < n; s++)
          /* ss must be >= w*4 (blit_dma CHECK). The source window is just
             scratch for timing, so a per-case stride is fine. */
          blit(OP_COPY, BM_TEX, BM_DST + s * rh * STRIDE, w, rh, w * 4u, STRIDE, 0, 0, 0);
      }
      blit_batch_end();
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      samples[r] = (t1 - t0) + (tick() - t1);
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.pixels = 40960u;
    p.flags = 1u;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u]; p.t_max = samples[BM_REPS - 1u];
    p.sub_min = subs[0];
    puts_("\r\nBM ");
    puts_(cases[i].tag);
    bm_field(" n=", p.cmds);
    bm_field(" px=", p.pixels);
    bm_field(" t_min=", p.t_min);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* Demo-mix probe: reproduce the live mode's HW half rectangle-for-rectangle,
   then time each ingredient separately. This replaces arithmetic done on
   per-pixel rates with a direct measurement of the actual scene the user sees.

   Ingredients (all inside the HW panel, same coordinates as bm_live_frame):
     A  one full-panel clear      320 x BM_PLAY_H      -> OP_FILL, 1 descriptor
     B  5 columns x rows of 64x64  tiles of one texture -> OP_COPY, 5*rows desc
     C  bm_live.blocks squares of bm_live.size          -> OP_FILL, n descriptors

   Modes: 0 = A+B+C (the real scene), 1 = A+C (no pictures), 2 = A only,
          3 = B only, 4 = C only. Comparing 0 against 1 isolates B directly. */
enum { DEMO_ALL = 0, DEMO_NOPIC, DEMO_CLEAR, DEMO_PIC, DEMO_BLOCKS };

static void bm_demo_issue(uint32_t fb, int mode) {
  uint32_t n = bm_live.blocks;
  uint32_t size = bm_live.size ? bm_live.size : 16u;

  blit_batch_begin();
  if (mode == DEMO_ALL || mode == DEMO_NOPIC || mode == DEMO_CLEAR)
    /* fb already points at the HW panel's top row (BM_DST + BM_PLAY_Y0*STRIDE),
       so BM_PLAY_Y0 must not be added a second time. */
    blit(OP_FILL, 0, fb + BM_PANEL_W * 4u,
         BM_PANEL_W, BM_PLAY_H, 4u, STRIDE, 0xff05070cu, 0, 0);

  if (mode == DEMO_ALL || mode == DEMO_PIC) {
    /* Same clipped bands as bm_live_picture_hw: 3 rows x 5 columns, last band
       58 rows, so this probe reproduces the live HW half command for command. */
    for (uint32_t ty = 0; ty < BM_PIC_ROWS; ty++)
      for (uint32_t tx = 0; tx < BM_TILE_COLS; tx++)
        blit(OP_COPY, BM_TEX,
             fb + ty * 64u * STRIDE + (BM_PANEL_W + tx * 64u) * 4u,
             64, bm_pic_band_h(ty), 256u, STRIDE, 0, 0, 0);
  }

  if (mode == DEMO_ALL || mode == DEMO_NOPIC || mode == DEMO_BLOCKS)
    for (uint32_t i = 0; i < n; i++)
      blit(OP_FILL, 0,
           fb + bm_rect[i].y * STRIDE + (BM_PANEL_W + bm_rect[i].x) * 4u,
           bm_live.rand_rect ? bm_rect[i].w : size,
           bm_live.rand_rect ? bm_rect[i].h : size,
           4u, STRIDE, 0xffff8000u, 0, 0);

  blit_batch_end();
}

static void bm_sweep_demo(void) {
  static const char *const names[] = { "m_all", "m_nopic", "m_clear", "m_pic", "m_blocks" };
  uint32_t fb = BM_DST + BM_PLAY_Y0 * STRIDE;   /* HW panel origin */

  for (int mode = DEMO_ALL; mode <= DEMO_BLOCKS; mode++) {
    BmPoint p = {0};
    uint32_t samples[BM_REPS], subs[BM_REPS], waits[BM_REPS];

    /* Settle any engine work left over from the previous mode before warming
       up, so modes cannot contaminate each other. */
    blit_fence();
    for (unsigned w = 0; w < BM_WARMUP; w++) bm_demo_issue(fb, mode);
    blit_fence();

    uint32_t e0 = B(0x60), c0 = blit_cmds;
    uint32_t fl0 = ring_flushes, st0 = ring_stalls;
    for (unsigned r = 0; r < BM_REPS; r++) {
      blit_fence();   /* untimed: drain the previous repetition */
      /* Drain outside the timed region: the previous repetition's tail must not
         be charged to this one (measured: it shifted components by 158us). */
      blit_fence();
      uint32_t done_before = B(0x64);
      uint32_t cmd_before = blit_cmds;
      uint32_t t0 = tick();
      bm_demo_issue(fb, mode);
      uint32_t t1 = tick();
      bm_hw_drain(done_before, blit_cmds - cmd_before);
      subs[r] = t1 - t0;
      waits[r] = tick() - t1;
      samples[r] = subs[r] + waits[r];
    }
    p.eng = (B(0x60) - e0) / BM_REPS;   /* per repetition */
    p.cmds = (blit_cmds - c0) / BM_REPS;
    p.pixels = 0;
    p.flags = 1u;
    p.flushes = (ring_flushes - fl0) / BM_REPS;
    p.stalls = (ring_stalls - st0) / BM_REPS;
    bm_sort(samples, BM_REPS); bm_sort(subs, BM_REPS); bm_sort(waits, BM_REPS);
    p.t_min = samples[0]; p.t_med = samples[(BM_REPS - 1u) / 2u]; p.t_max = samples[BM_REPS - 1u];
    p.sub_min = subs[0]; p.wait_min = waits[0];
    puts_("\r\nBM ");
    puts_(names[mode]);
    bm_field(" n=", p.cmds);
    bm_field(" px=", p.pixels);
    bm_field(" t_min=", p.t_min);
    bm_field(" t_med=", p.t_med);
    bm_field(" t_max=", p.t_max);
    bm_field(" eng=", p.eng);
    bm_field(" sub=", p.sub_min);
    bm_field(" wait=", p.wait_min);
    bm_field(" fl=", p.flags);
    uart_service();
  }
}

/* ---------------------------------------------------------------- entry */
#define BM_MATRIX_FRAMES 30u
static void bm_matrix_report(uint32_t blk,uint32_t sz,uint32_t rnd){
 puts_("\r\nBMM");
 bm_field(" blk=",blk);bm_field(" sz=",sz);bm_field(" rnd=",rnd);
 bm_field(" cpu=",bm_live.cpu_us);bm_field(" hw=",bm_live.hw_us);
 bm_field(" eng=",bm_live.eng_pct_x10);bm_field(" eff=",bm_live.eff_x100);
 bm_field(" sub=",bm_live.sub_us);bm_field(" wait=",bm_live.wait_us);
 bm_field(" loop=",bm_live.loop_us);bm_field(" cmds=",bm_live.cmds_issued);
 bm_field(" px=",bm_live.px_issued);bm_field(" chk=",bm_live.chk_bad);
 uart_service();
}
/* UART 'm': run the full block-count/size/random matrix on this board and print
   one BMM line per cell. The matrix is intentionally separate from the live
   scene so the data campaign is one keystroke and cannot suffer key drops. */
static void bm_run_matrix(uint32_t *fbp){
 static const uint32_t counts[]={256u,512u,1024u,2048u};
 static const uint32_t sizes[]={16u,8u,4u,2u,1u};
 uint32_t fb=*fbp;
 for(unsigned ci=0;ci<sizeof(counts)/sizeof(counts[0]);ci++)
  for(unsigned si=0;si<sizeof(sizes)/sizeof(sizes[0]);si++)
   for(unsigned rnd=0;rnd<2;rnd++){
    bm_live.blocks=counts[ci];bm_live.size=sizes[si];
    bm_live.rand_rect=rnd;bm_live.run_cpu=bm_live.run_hw=1u;
    bm_live.images=3u;bm_live.period=8u;
    if(rnd)bm_make_rects();
    bm_live_reset_stats();
    for(unsigned f=0;f<BM_MATRIX_FRAMES;f++){
     bm_live_frame(fb);
     bm_live_draw_hud(fb);
     fb=present(fb);
    }
    bm_matrix_report(counts[ci],sizes[si],rnd);
    present_wait();
   }
 bm_live.blocks=64u;bm_live.size=16u;bm_live.rand_rect=0u;
 bm_live.images=3u;bm_live.period=8u;bm_live_reset_stats();
 *fbp=fb;
}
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

  /* Default live scene first: the demo-mix probe below must measure exactly the
     scene the user sees, so the parameters and block table are set up here
     rather than after the sweeps. */
  bm_live.blocks = 64; bm_live.size = 16; bm_live.images = 3;
  bm_live.period = 8; bm_live.run_cpu = bm_live.run_hw = 1; bm_live.cursor = 0;
  bm_srand(0x5eed1234u);
  for (uint32_t i = 0; i < BM_MAX_BLOCKS; i++) {
    bm_rect[i].x = bm_rand() % (BM_PANEL_W - 8u);
    bm_rect[i].y = bm_rand() % (BM_PLAY_H - 8u);
    bm_rect[i].w = bm_rect[i].h = 16u;
    bm_dx[i] = 1u + bm_rand() % 3u; bm_dy[i] = 1u + bm_rand() % 3u;
    if (bm_rand() & 1u) bm_dx[i] = (uint32_t)-((int32_t)bm_dx[i]);
    if (bm_rand() & 1u) bm_dy[i] = (uint32_t)-((int32_t)bm_dy[i]);
  }

  bm_sweep_area(OP_FILL,  "fill");
  bm_sweep_area(OP_COPY,  "copy");
  bm_sweep_area(OP_BLEND, "blend");
  bm_sweep_cmds();
  bm_sweep_submit();
  bm_sweep_cache();
  bm_sweep_bookkeeping();
  bm_sweep_call();
  bm_sweep_looponly();
  bm_p_zero();
  bm_p_emit_nocommit();
  bm_p_spflush();
  bm_p_engcheck();
  bm_p_rowwidth2();
  bm_p_merge();
  bm_probe_backpressure();
  bm_probe_shape();
  bm_probe_rows();
  bm_probe_narrow();
  bm_sweep_demo();
  bm_probe_cpi();
  bm_probe_st20();
  bm_probe_sync();
  bm_probe_rowwidth();
  bm_probe_picture();
  bm_sweep_textures();
  /* The descriptor-store probes deliberately scribble over the texture
     scratch region. Restore the nine picture tiles before entering live mode,
     otherwise both the CPU reference and the engine copy descriptor words. */
  bm_make_textures();

  puts_("\r\nBM end\r\n");
  uart_service();

  /* Interactive phase: split screen, D-pad adjusts, A runs/pauses, B resets,
     START leaves. Kept after the scan so a headless run finishes on its own. */
  gc_reset_input();
  gc_uart_report("bench", "live");

  for (;;) {
    uint32_t loop_t0 = tick();
    GcInput in = gc_poll();
    if (in.back) break;
    if (in.rise & GC_A) { bm_live.run_cpu ^= 1u; bm_live_reset_stats(); }
    if (in.rise & GC_B) { bm_live.run_hw ^= 1u; bm_live_reset_stats(); }
    if (in.ch == 'c')   { bm_live_reset_stats(); }
    if (in.rise & GC_UP) {
      if (bm_live.blocks < BM_MAX_BLOCKS) bm_live.blocks += 32;
      if (bm_live.rand_rect) bm_make_rects();
      bm_live_reset_stats();
    }
    if (in.rise & GC_DOWN) {
      if (bm_live.blocks > 0) bm_live.blocks -= 32;
      if (bm_live.rand_rect) bm_make_rects();
      bm_live_reset_stats();
    }
    if (in.rise & GC_RIGHT){ if (bm_live.size < 96) bm_live.size += 8;
                             bm_live.rand_rect = 0; bm_live_reset_stats(); }
    if (in.rise & GC_LEFT) { if (bm_live.size > 8) bm_live.size -= 8;
                             bm_live.rand_rect = 0; bm_live_reset_stats(); }
    if (in.rise & GC_Y)    { bm_live.images = (bm_live.images + 3u) % 4u;
                             bm_live.period = bm_live.period >= 32u ? 1u : bm_live.period * 2u;
                             bm_live_reset_stats(); }
    if (in.rt >= 24u)      { if (!bm_live.period) bm_live.period = 1u;
                             bm_live.period = bm_live.period >= 32u ? 1u : bm_live.period * 2u; }
    if (in.ch == 'r')      { bm_live.rand_rect ^= 1u;
                             if (bm_live.rand_rect) bm_make_rects();
                             bm_live_reset_stats(); }
    if (in.ch == ';')      { ring_toggle(); bm_live_reset_stats(); }
    if (in.ch == 'm')      { bm_run_matrix(&fb); bm_live_reset_stats(); }

    bm_live_frame(fb);
    bm_live_draw_hud(fb);
    fb = present(fb);
    {
      /* Whole iteration: CPU half + HW half + HUD/UI + present/VBlank. This is
         the honest frame period; HALVES deliberately excludes the last two. */
      uint32_t loop_t1 = tick();
      bm_live.loop_us_raw = (loop_t1 - loop_t0) / 100u;
      bm_live.loop_us = bm_live.loop_us
          ? (bm_live.loop_us * 7u + bm_live.loop_us_raw) / 8u
          : bm_live.loop_us_raw;
      if (!bm_live.loop_min || bm_live.loop_us_raw < bm_live.loop_min)
        bm_live.loop_min = bm_live.loop_us_raw;
      if (bm_live.loop_us_raw > bm_live.loop_max)
        bm_live.loop_max = bm_live.loop_us_raw;
    }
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
      bm_field(" bm_runcpu=", bm_live.run_cpu);
      bm_field(" bm_runhw=", bm_live.run_hw);
      bm_field(" bm_rand=", bm_live.rand_rect);
      bm_field(" bm_run=", (bm_live.run_cpu ? 1u : 0u) | (bm_live.run_hw ? 2u : 0u));
      bm_field(" bm_engpct=", bm_live.eng_pct_x10);
      bm_field(" bm_engcyc=", bm_live.eng_cyc);
      bm_field(" bm_engcycs=", bm_live.eng_cyc_s);
      /* Raw + derived values, so the host can check every number on screen:
         pct_x10 == engcycs*10/hw_us (both smoothed), eff_x100 == px*100/engcycs. */
      bm_field(" bm_cpuraw=", bm_live.cpu_us_raw);
      bm_field(" bm_hwraw=", bm_live.hw_us_raw);
      bm_field(" bm_cmds=", bm_live.cmds_issued);
      bm_field(" bm_stalls=", bm_live.stalls);
      bm_field(" bm_stallus=", bm_live.stall_us);
      bm_field(" bm_flushes=", bm_live.flushes);
      bm_field(" bm_flushus=", bm_live.flush_us);
      bm_field(" bm_px=", bm_live.px_issued);
      bm_field(" bm_eff=", bm_live.eff_x100);
      bm_field(" bm_loop=", bm_live.loop_us);
      bm_field(" bm_loopraw=", bm_live.loop_us_raw);
      bm_field(" bm_sub=", bm_live.sub_us);
      bm_field(" bm_wait=", bm_live.wait_us);
      bm_field(" bm_sync=", bm_live.sync_us);
      bm_field(" bm_subraw=", bm_live.sub_us_raw);
      bm_field(" bm_waitraw=", bm_live.wait_us_raw);
      bm_field(" bm_syncraw=", bm_live.sync_us_raw);
      bm_field(" bm_loopmin=", bm_live.loop_min);
      bm_field(" bm_loopmax=", bm_live.loop_max);
      bm_field(" bm_chkbad=", bm_live.chk_bad);
    }
  }

  blit_fence();
  present_wait();
  triple_buffer = saved_triple;
  *fbin = fb;
  gc_reset_input();
  gc_uart_report("exit", "bench");
}
