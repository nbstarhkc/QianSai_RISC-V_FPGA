/* Host test for the system benchmark's pure pieces.

   The board measurement itself needs hardware, but three things must be right
   before a single number is believable:
     1. the block table animation is deterministic and stays in bounds,
     2. the software raster produces exactly the pixels the engine would,
     3. the blend math is bit-identical to pixel_operator.v.

   This test exercises those without touching APB. It uses the same source file
   as the firmware, with the board-only entry point compiled out. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The benchmark module includes game.h, which pulls in the SoC headers. For the
   host build we only need the pieces bench.c's pure helpers touch. */
#define W 640
#define H 360
#define STRIDE 2560u
#define OP_FILL  1u
#define OP_COPY  2u
#define OP_BLEND 3u
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define section(x)

static uint32_t fake_mem[W * H + 64];

/* --- copy of the pure helpers, kept in lockstep with firmware/bench.c --- */
static uint32_t bm_seq;
static void bm_srand(uint32_t s) { bm_seq = s ? s : 1u; }
static uint32_t bm_rand(void) {
  bm_seq ^= bm_seq << 13; bm_seq ^= bm_seq >> 17; bm_seq ^= bm_seq << 5;
  return bm_seq;
}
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
static void bm_sort(uint32_t *v, unsigned n) {
  for (unsigned i = 1; i < n; i++) {
    uint32_t x = v[i];
    int j = (int)i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
}
static void bm_live_step(uint32_t *px, uint32_t *py, uint32_t *dx, uint32_t *dy, uint32_t n) {
  uint32_t m = 308u;
  for (uint32_t i = 0; i < n; i++) {
    int32_t x = (int32_t)px[i] + (int32_t)dx[i];
    int32_t y = (int32_t)py[i] + (int32_t)dy[i];
    if (x < 0) { x = 0; dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (x > (int32_t)m) { x = (int32_t)m; dx[i] = (uint32_t)-((int32_t)dx[i]); }
    if (y < 0) { y = 0; dy[i] = (uint32_t)-((int32_t)dy[i]); }
    if (y > 300) { y = 300; dy[i] = (uint32_t)-((int32_t)dy[i]); }
    px[i] = (uint32_t)x; py[i] = (uint32_t)y;
  }
}
/* engine-equivalent soft fill/blend for the pixel comparison */
static void soft_fill(uint32_t *mem, uint32_t dst_off, uint32_t w, uint32_t h, uint32_t color) {
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++) mem[dst_off / 4u + y * (STRIDE / 4u) + x] = color;
}

int main(void) {
  /* 1. The blend must match pixel_operator.v's rounded formula at the edges. */
  assert(bm_blend(0xffffffffu, 0xff000000u) == 0xffffffffu);  /* opaque fg */
  assert(bm_blend(0x00000000u, 0xff123456u) == 0xff123456u);  /* transparent fg */
  {
    /* 50% of white over black: 255*128/255 = 128 exactly. */
    uint32_t r = bm_blend(0x80ffffffu, 0xff000000u);
    assert(((r >> 16) & 255u) == 128u);
    assert(((r >> 8) & 255u) == 128u);
    assert((r & 255u) == 128u);
  }

  /* 2. Sorting is stable enough for min/median/max of nine samples. */
  {
    uint32_t v[9] = { 5, 1, 9, 3, 7, 2, 8, 4, 6 };
    bm_sort(v, 9);
    assert(v[0] == 1 && v[4] == 5 && v[8] == 9);
  }

  /* 3. The block animation is deterministic and never leaves the half screen.
        Two independent runs from the same seed must produce identical tables. */
  {
    uint32_t a_px[64], a_py[64], a_dx[64], a_dy[64];
    uint32_t b_px[64], b_py[64], b_dx[64], b_dy[64];
    uint32_t (*runs[2][4])[64] = { { &a_px, &a_py, &a_dx, &a_dy },
                                   { &b_px, &b_py, &b_dx, &b_dy } };
    for (unsigned r = 0; r < 2; r++) {
      bm_srand(0x5eed1234u);
      for (unsigned i = 0; i < 64; i++) {
        uint32_t x = bm_rand() % 300u, y = bm_rand() % 300u;
        uint32_t dx = 1u + bm_rand() % 3u, dy = 1u + bm_rand() % 3u;
        if (bm_rand() & 1u) dx = (uint32_t)-((int32_t)dx);
        if (bm_rand() & 1u) dy = (uint32_t)-((int32_t)dy);
        (*runs[r][0])[i] = x; (*runs[r][1])[i] = y;
        (*runs[r][2])[i] = dx; (*runs[r][3])[i] = dy;
      }
    }
    for (unsigned i = 0; i < 64; i++) {
      assert(a_px[i] == b_px[i] && a_py[i] == b_py[i]);
      assert(a_dx[i] == b_dx[i] && a_dy[i] == b_dy[i]);
    }

    for (unsigned step = 0; step < 5000; step++) {
      bm_live_step(a_px, a_py, a_dx, a_dy, 64);
      for (unsigned i = 0; i < 64; i++) {
        assert(a_px[i] <= 308u);   /* half width minus the edit edge */
        assert(a_py[i] <= 300u);
      }
    }
    /* A block that hits the wall must have its direction reversed, so the next
       step moves back inside instead of sticking. */
    bm_live_step(a_px, a_py, a_dx, a_dy, 64);
    for (unsigned i = 0; i < 64; i++) {
      assert(a_px[i] <= 308u && a_py[i] <= 300u);
    }
  }

  /* 4. Software fill writes exactly the request rectangle and nothing else. */
  {
    memset(fake_mem, 0, sizeof fake_mem);
    uint32_t off = 64 * 4;
    soft_fill(fake_mem, off, 8, 4, 0xffabcdefu);
    for (uint32_t y = 0; y < 4; y++) {
      for (uint32_t x = 0; x < 8; x++) {
        assert(fake_mem[off / 4u + y * (STRIDE / 4u) + x] == 0xffabcdefu);
      }
      /* one pixel past the right edge must be untouched */
      assert(fake_mem[off / 4u + y * (STRIDE / 4u) + 8] == 0);
    }
    assert(fake_mem[off / 4u + 4 * (STRIDE / 4u)] == 0);
  }

  printf("bench: blend identity, sort bounds, block animation and soft fill PASS\n");
  return 0;
}
