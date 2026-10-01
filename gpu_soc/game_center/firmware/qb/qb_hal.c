/* Platform layer for quantum-burst (MIT, (c) Devon Powell) inside the boot
   game center.

   The game sources under qb/src and qb/inc are the branch's originals (two
   clearly marked porting edits: an A button also starts the menu, and the
   credits screen restarts play because it needs a text/fade path we do not
   implement). Everything below maps the SGDK surface they use onto the
   main-branch RTL:

     stage background : ONE op=2 COPY of the 320x224 window out of a 576-column
                        ARGB ring that mirrors the game's own 1664x384 art
     sprite / text    : ONE op=3 alpha BLEND per sprite or glyph
     VDP_resetScreen  : ONE op=1 FILL
     frame flip       : main's blocking two-buffer present() (FB2 stays off the
                        scanout so the stage ring can live there)

   The branch ran this game on its own RTL with a 640x480 output; here the
   320x224 Genesis screen is centred on main's 640x360 frame at (160,68). */
#include "game.h"
#include "gc_common.h"
#include "qb_mem.h"
#include "genesis.h"
#include "qb_sprites.h"

#define QB_GAME_W  (int)320
#define QB_GAME_H  (int)224
#define QB_OFFSET_X 160
#define QB_OFFSET_Y 68

/* Art blobs embedded by scripts/build_firmware.py (objcopy -I binary): every
   sheet is zlib Z_FIXED raw deflate and is expanded into the DMA window at
   start; the stage blob is the compressed 8-bit column-major index plane plus
   its palette. */
extern const unsigned char _binary_qb_stage_z_bin_start[];
extern const unsigned char _binary_qb_stage_z_bin_end[];
extern const unsigned char _binary_qb_stage_pal_bin_start[];
extern const unsigned char _binary_qb_stage_pal_bin_end[];
extern const unsigned char _binary_qb_ship_z_bin_start[];
extern const unsigned char _binary_qb_ship_z_bin_end[];
extern const unsigned char _binary_qb_mine_z_bin_start[];
extern const unsigned char _binary_qb_mine_z_bin_end[];
extern const unsigned char _binary_qb_title_z_bin_start[];
extern const unsigned char _binary_qb_title_z_bin_end[];
extern const unsigned char _binary_qb_font_z_bin_start[];
extern const unsigned char _binary_qb_font_z_bin_end[];

#define QB_BLOB_LEN(a) ((uint32_t)((a##_end) - (a##_start)))

/* Column-major 8-bit stage art + palette: CPU-only, far above the affine
   window, and 639 KiB so it must not sit in the 44 KiB OCR region. */
static uint8_t  qb_stage_idx[QB_MAP_W * QB_MAP_H] GC_DDR;
static uint32_t qb_stage_pal[256]                 GC_DDR;
static uint32_t qb_ring_filled                    GC_DDR;
static uint32_t qb_ring_last_cam                  GC_DDR;

static uint32_t g_back, g_front;
static uint8_t  qb_exit;

bool qbShouldExit(void) { return qb_exit ? TRUE : FALSE; }

// ---------------------------------------------------------------- raw copy
static void copy_to_ddr(uint32_t dst, const void *src, uint32_t bytes) {
  uint8_t *d = (uint8_t *)(uintptr_t)dst;
  const uint8_t *s = (const uint8_t *)src;
  while (bytes--) *d++ = *s++;
}

// ---------------------------------------------------------------- stage ring
/* Expand one stage column (x, all 384 rows) from the index plane into the ring.
   Ring slot = x % QB_RING_COLS; the camera only moves forward, so a slot is
   never overwritten while the on-screen window can still reach it. */
static void ring_column(uint32_t x) {
  const uint8_t *src = qb_stage_idx + x * QB_MAP_H;
  uint32_t *dst = (uint32_t *)(uintptr_t)(QB_RING_BASE + (x % QB_RING_COLS) * 4u);
  /* The compressed indices are column-major; DMA scanlines are row-major. */
  for (uint32_t y = 0; y < QB_MAP_H; y++) dst[y * QB_RING_COLS] = qb_stage_pal[src[y]];
}

static uint32_t ring_target(uint32_t cam) { return cam + QB_GAME_W; }

/* Columns the current frame reads must already be in DDR (a previous frame's
   cache flush made them visible to the engine). */
static void ring_require(uint32_t cam) {
  uint32_t need = ring_target(cam);
  if (need > QB_MAP_W) need = QB_MAP_W;
  if (qb_ring_filled < need) {
    while (qb_ring_filled < need) ring_column(qb_ring_filled++);
    sync_cache();                 /* engine must see these writes this frame */
    barrier();
  }
}

/* Keep roughly 160 columns of look-ahead in the ring. Two to three columns per
   frame covers the stage's 2 px/frame scroll plus the player's own speed. */
static void ring_prefetch(uint32_t cam, uint32_t budget) {
  uint32_t want = ring_target(cam) + 160u;
  if (want > QB_MAP_W) want = QB_MAP_W;
  while (qb_ring_filled < want && budget--) ring_column(qb_ring_filled++);
}

// ---------------------------------------------------------------- sprite engine
#define MAX_SPRITES 64
static Sprite g_sprites[MAX_SPRITES];

void SPR_init(void) { memset(g_sprites, 0, sizeof(g_sprites)); }

Sprite* SPR_addSpriteExSafe(const SpriteDefinition* def, s16 x, s16 y, u16 attr, u16 flags) {
  (void)attr; (void)flags;
  for (int i = 0; i < MAX_SPRITES; i++) {
    if (!g_sprites[i].used) {
      Sprite* s = &g_sprites[i];
      s->used = 1; s->def = def; s->x = x; s->y = y;
      s->anim = 0; s->frame = 0; s->visible = 1; s->vflip = 0;
      return s;
    }
  }
  return 0;
}
Sprite* SPR_addSpriteSafe(const SpriteDefinition* def, s16 x, s16 y, u16 attr) {
  return SPR_addSpriteExSafe(def, x, y, attr, 0);
}
void SPR_releaseSprite(Sprite* s) { if (s) s->used = 0; }
void SPR_setPosition(Sprite* s, s16 x, s16 y) { if (s) { s->x = x; s->y = y; } }
void SPR_setAnim(Sprite* s, u16 anim) { if (s) s->anim = (u8)anim; }
void SPR_setAnimAndFrame(Sprite* s, u16 anim, u16 frame) { if (s) { s->anim = (u8)anim; s->frame = (u8)frame; } }
void SPR_setVisibility(Sprite* s, bool visible) { if (s) s->visible = visible ? 1 : 0; }
void SPR_setVFlip(Sprite* s, bool flip) { if (s) s->vflip = flip ? 1 : 0; }
bool SPR_isVisible(const Sprite* s, bool recompute) { (void)recompute; return s && s->used && s->visible; }
void SPR_update(void) { /* drawing happens in SYS_doVBlankProcess */ }

static uint32_t g_sprDrawn;

static void drawSprites(void) {
  uint32_t n = 0;
  for (int i = 0; i < MAX_SPRITES; i++) {
    Sprite* s = &g_sprites[i];
    if (!s->used || !s->visible || !s->def) continue;
    const SpriteDefinition* d = s->def;
    if (s->anim >= d->rows || s->frame >= d->cols) continue;
    int sx = QB_OFFSET_X + s->x;
    int sy = QB_OFFSET_Y + s->y;
    if (sx + (int)d->frameW <= QB_OFFSET_X || sy + (int)d->frameH <= QB_OFFSET_Y) continue;
    if (sx >= QB_OFFSET_X + QB_GAME_W || sy >= QB_OFFSET_Y + QB_GAME_H) continue;
    int x0 = sx < QB_OFFSET_X ? QB_OFFSET_X : sx;
    int y0 = sy < QB_OFFSET_Y ? QB_OFFSET_Y : sy;
    int x1 = sx + d->frameW, y1 = sy + d->frameH;
    if (x1 > QB_OFFSET_X + QB_GAME_W) x1 = QB_OFFSET_X + QB_GAME_W;
    if (y1 > QB_OFFSET_Y + QB_GAME_H) y1 = QB_OFFSET_Y + QB_GAME_H;
    uint32_t sheetW = (uint32_t)d->frameW * d->cols;
    uint32_t off = (((uint32_t)s->anim * d->frameH + (uint32_t)(y0 - sy)) * sheetW +
                    (uint32_t)s->frame * d->frameW + (uint32_t)(x0 - sx)) * 4u;
    const u32* base = s->vflip ? d->atlasF : d->atlas;
    /* op=3 alpha blend: the atlases carry alpha 0 outside the sprite, so the
       Genesis colour key (index 0) is reproduced bit-exactly. */
    blit(OP_BLEND, (uint32_t)(uintptr_t)base + off,
         g_back + (uint32_t)y0 * STRIDE + (uint32_t)x0 * 4u,
         (uint32_t)(x1 - x0), (uint32_t)(y1 - y0), sheetW * 4u, STRIDE, 0, 0, 0);
    n++;
  }
  g_sprDrawn = n;
}

// ---------------------------------------------------------------- map (background)
static Map g_map;
static uint32_t g_mapX, g_mapY;
static u8 g_mapOn;

Map* MAP_create(const void* def, u16 plane, u16 attr) { (void)def; (void)plane; (void)attr; return &g_map; }

void MAP_scrollTo(Map* m, s32 x, s32 y) {
  (void)m;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x > (s32)(QB_MAP_W - QB_GAME_W)) x = (s32)(QB_MAP_W - QB_GAME_W);
  if (y > (s32)(QB_MAP_H - QB_GAME_H)) y = (s32)(QB_MAP_H - QB_GAME_H);
  g_mapX = (uint32_t)x; g_mapY = (uint32_t)y;
  g_mapOn = 1;
}

void MAP_release(Map* m) { (void)m; g_mapOn = 0; }

/* One COPY of the visible window out of the ring. The 320 px window can wrap
   around the end of the ring, in which case it is split into two copies. */
static void drawStageRing(void) {
  uint32_t camX = g_mapX, camY = g_mapY;
  if (camX + QB_GAME_W > QB_MAP_W) camX = QB_MAP_W - QB_GAME_W;
  uint32_t slot = camX % QB_RING_COLS;
  uint32_t first = QB_RING_COLS - slot;
  if (first > QB_GAME_W) first = QB_GAME_W;
  uint32_t dst = g_back + (uint32_t)QB_OFFSET_Y * STRIDE + (uint32_t)QB_OFFSET_X * 4u;
  uint32_t src = QB_RING_BASE + (camY * QB_RING_COLS + slot) * 4u;
  blit(OP_COPY, src, dst, first, QB_GAME_H, QB_RING_COLS * 4u, STRIDE, 0, 0, 0);
  if (first < (uint32_t)QB_GAME_W) {
    blit(OP_COPY, QB_RING_BASE + camY * QB_RING_COLS * 4u,
         dst + first * 4u, QB_GAME_W - first, QB_GAME_H,
         QB_RING_COLS * 4u, STRIDE, 0, 0, 0);
  }
}

// ---------------------------------------------------------------- text plane
/* Characters stay on the plane until cleared, so they are recorded here and
   re-blitted every frame from the 8x8 font atlas (one blend per glyph). */
#define TEXT_COLS (QB_GAME_W / 8)
#define TEXT_ROWS (QB_GAME_H / 8)
static u8 g_text[TEXT_ROWS][TEXT_COLS];

void VDP_drawText(const char* text, u16 x, u16 y) {
  if (y >= TEXT_ROWS) return;
  while (*text && x < TEXT_COLS) g_text[y][x++] = (u8)*text++;
}

void VDP_clearText(u16 x, u16 y, u16 w) {
  if (y >= TEXT_ROWS) return;
  while (w-- && x < TEXT_COLS) g_text[y][x++] = 0;
}

static void drawText(void) {
  for (int y = 0; y < TEXT_ROWS; y++) for (int x = 0; x < TEXT_COLS; x++) {
    int c = g_text[y][x];
    if (c < QB_FONT_FIRST || c > 126) continue;
    int sx = QB_OFFSET_X + x * 8, sy = QB_OFFSET_Y + y * 8;
    if (sx < QB_OFFSET_X || sy < QB_OFFSET_Y) continue;
    if (sx + 8 > QB_OFFSET_X + QB_GAME_W || sy + 8 > QB_OFFSET_Y + QB_GAME_H) continue;
    blit(OP_BLEND, (uint32_t)(uintptr_t)QB_FONT_ATLAS + (uint32_t)(c - QB_FONT_FIRST) * 256u,
         g_back + (uint32_t)sy * STRIDE + (uint32_t)sx * 4u, 8, 8, 32, STRIDE, 0, 0, 0);
  }
}

// ---------------------------------------------------------------- palettes
/* The ARGB atlases already carry the stage's colours, so the Genesis palette
   calls are inert; fades only drive the frame counters the game waits on. */
const u16 palette_black[16] = {0};
void PAL_setPalette(u16 pal, const u16* data, u16 dma) { (void)pal; (void)data; (void)dma; }
void PAL_setColor(u16 index, u16 color) { (void)index; (void)color; }

static u16 g_fadeLeft;
static u8 g_fadeMode;   // 0 none, 1 white flash, 2 black

void PAL_fadeTo(u16 from, u16 to, const u16* pal, u16 numFrame, bool async) {
  (void)from; (void)to; (void)async;
  g_fadeLeft = numFrame; g_fadeMode = (pal && pal[0] == 0x0FFF) ? 1 : 0;
}
void PAL_fadeInPalette(u16 pal, const u16* data, u16 numFrame, bool async) {
  (void)pal; (void)data; (void)async; g_fadeLeft = numFrame; g_fadeMode = 0;
}
void PAL_fadeOutPalette(u16 pal, u16 numFrame, bool async) {
  (void)pal; (void)async; g_fadeLeft = numFrame; g_fadeMode = 2;
}
bool PAL_isDoingFade(void) {
  if (g_fadeLeft) { g_fadeLeft--; return TRUE; }
  return FALSE;
}

// ---------------------------------------------------------------- vdp / system
void VDP_init(void) { qbPlatformInit(); }
void VDP_setScreenWidth320(void) {}
void VDP_setScreenHeight224(void) {}
void VDP_setScreenHeight240(void) {}
u16 VDP_getScreenWidth(void) { return (u16)QB_GAME_W; }
u16 VDP_getScreenHeight(void) { return (u16)QB_GAME_H; }

void VDP_resetScreen(void) {
  blit(OP_FILL, 0, g_back, W, H, 4, STRIDE, 0xff000000u, 0, 0);
  g_mapOn = 0;
  memset(g_text, 0, sizeof(g_text));
}
void VDP_showFPS(bool a, u16 x, u16 y) { (void)a; (void)x; (void)y; }
void VDP_showCPULoad(u16 x, u16 y) { (void)x; (void)y; }

// ---------------------------------------------------------------- input
static u16 g_joyPrev;
static void (*g_joyHandler)(u16 joy, u16 changed, u16 state);
static u16 g_joyState GC_DDR;

u16 JOY_readJoypad(u16 joy) { (void)joy; return g_joyState; }
static s16 g_joyAx, g_joyAy;
void JOY_readAnalog(s16 *ax, s16 *ay) { *ax = g_joyAx; *ay = g_joyAy; }
void JOY_setEventHandler(void (*handler)(u16 joy, u16 changed, u16 state)) { g_joyHandler = handler; }

/* The launcher's unified input carries the PC keyboard, the Play.bat
   controller and the wireless gamepad: A is confirm/fire, B or X is START
   (pause), and Start/Back on the pad is the Q action handled below. */
static void qbPollInput(GcInput *in) {
  u16 state = 0;
  if (in->pad & GC_LEFT)  state |= BUTTON_LEFT;
  if (in->pad & GC_RIGHT) state |= BUTTON_RIGHT;
  if (in->pad & GC_UP)    state |= BUTTON_UP;
  if (in->pad & GC_DOWN)  state |= BUTTON_DOWN;
  if (in->pad & GC_A)     state |= BUTTON_A;
  if (in->pad & GC_B)     state |= BUTTON_START;
  g_joyAx = in->ax; g_joyAy = in->ay;
  g_joyState = state;
  if (in->back) qb_exit = 1;
  if (g_joyHandler) {
    u16 changed = (u16)(state ^ g_joyPrev);
    g_joyPrev = state;
    g_joyHandler(JOY_1, changed, state);
  }
}

// ---------------------------------------------------------------- frame present
static uint32_t qb_frames GC_DDR;

void SYS_doVBlankProcess(void) {
  GcInput in = gc_poll();
  qbPollInput(&in);
  if (in.hold) gc_hold_for_capture(g_back);
  if (in.grab) {
    blit_fence();
    present_wait();
    sync_cache(); barrier();
    gc_capture(V(0x10));
  }

  blit_batch_begin();
  if (g_mapOn) {
    if (g_mapX < qb_ring_last_cam) qb_ring_filled = 0;   /* stage restarted */
    ring_require(g_mapX);
    drawStageRing();
    qb_ring_last_cam = g_mapX;
  } else {
    blit(OP_FILL, 0, g_back + (uint32_t)QB_OFFSET_Y * STRIDE + (uint32_t)QB_OFFSET_X * 4u,
         QB_GAME_W, QB_GAME_H, 4, STRIDE, 0xff000000u, 0, 0);
  }
  drawSprites();
  drawText();
  if (g_fadeLeft) {
    uint32_t c = (g_fadeMode == 1) ? 0xffffffffu : 0xff000000u;
    if (g_fadeMode) blit(OP_FILL, 0, g_back + (uint32_t)QB_OFFSET_Y * STRIDE + (uint32_t)QB_OFFSET_X * 4u,
                         QB_GAME_W, QB_GAME_H, 4, STRIDE, c, 0, 0);
  }
  /* Ring columns written this frame only need to reach DDR before the NEXT
     frame reads them, so the look-ahead fill rides the frame-end cache flush. */
  if (g_mapOn) ring_prefetch(g_mapX, 6);
  blit_batch_end();               /* waits for every command of this frame */
  sync_cache(); barrier();        /* publish ring/CPU writes to the engine */

  uint32_t next = present(g_back);
  g_front = g_back;
  g_back = next;

  qb_frames++;
  if ((qb_frames % 120u) == 0u) {
    gc_uart_report("play", "qb");
    report(" qb_spr=", g_sprDrawn);
    report(" qb_map=", (g_mapY << 16) | g_mapX);
    report(" qb_ring=", qb_ring_filled);
    report(" qb_pad=", g_joyState);
    for (unsigned i = 0; i < MAX_SPRITES; i++) {
      const Sprite *s = &g_sprites[i];
      if (s->used && s->def && s->def->atlas == k_shipSprite.atlas) {
        report(" qb_player=", ((uint32_t)(uint16_t)s->y << 16) | (uint16_t)s->x);
        break;
      }
    }
  }
}

void SYS_die(const char* location, const char* message) {
  puts_("QB SYS_die: "); puts_(location ? location : "?");
  puts_(" "); puts_(message ? message : "?"); puts_("\r\n");
  fail(0x71);
}

void log(const char* fmt, ...) { (void)fmt; }

// ---------------------------------------------------------------- libc bits
/* memcpy/memset/strlen come from firmware/memory.c; the game only needs free
   and a first-fit allocator for its actors, on top of those. */
int sprintf(char* dst, const char* fmt, ...) { (void)dst; (void)fmt; return 0; }

/* SGDK's approximated distance (copied verbatim, MIT): the actors use it for
   collision and homing. */
u32 getApproximatedDistance(s32 dx, s32 dy) {
  u32 mn, mx;
  if (dx < 0) dx = -dx;
  if (dy < 0) dy = -dy;
  if (dx < dy) { mn = (u32)dx; mx = (u32)dy; } else { mn = (u32)dy; mx = (u32)dx; }
  return ((mx << 8) + (mx << 3) - (mx << 4) - (mx << 1) +
          (mn << 7) - (mn << 5) + (mn << 3) - (mn << 1)) >> 8;
}

/* ---- first-fit allocator: the game mallocs actors/mines as they spawn ---- */
#define QB_HEAP_SIZE (96u * 1024u)
typedef struct blk { struct blk* next; u32 size; u32 free; } __attribute__((aligned(8))) blk_t;
static u8 g_heap[QB_HEAP_SIZE] GC_DDR __attribute__((aligned(8)));
static blk_t* g_head;

static void heapInit(void) {
  g_head = (blk_t*)(void*)g_heap;
  g_head->next = 0;
  g_head->size = QB_HEAP_SIZE - sizeof(blk_t);
  g_head->free = 1;
}

void* malloc(size_t n) {
  if (!g_head) heapInit();
  if (!n || n > QB_HEAP_SIZE - sizeof(blk_t)) return 0;
  n = (n + 7u) & ~(size_t)7u;
  for (blk_t* b = g_head; b; b = b->next) {
    if (b->free && b->size >= n) {
      if (b->size >= n + sizeof(blk_t) + 8u) {
        blk_t* s = (blk_t*)(void*)((u8*)b + sizeof(blk_t) + n);
        s->size = b->size - n - sizeof(blk_t);
        s->free = 1;
        s->next = b->next;
        b->next = s;
        b->size = n;
      }
      b->free = 0;
      return (u8*)b + sizeof(blk_t);
    }
  }
  return 0;
}

void free(void* p) {
  if (!p) return;
  blk_t* b = (blk_t*)(void*)((u8*)p - sizeof(blk_t));
  b->free = 1;
  if (b->next && b->next->free) {
    b->size += sizeof(blk_t) + b->next->size;
    b->next = b->next->next;
  }
  if (g_head != b) {
    blk_t* prev = g_head;
    while (prev->next && prev->next != b) prev = prev->next;
    if (prev->free) {
      prev->size += sizeof(blk_t) + b->size;
      prev->next = b->next;
    }
  }
}

// ---------------------------------------------------------------- platform entry
/* Called from the game's init() through VDP_init(): bring up the display path,
   upload the art, and expand the stage into the CPU-only index plane. */
void qbPlatformInit(void) {
  frame_pipeline_stats_reset();
  puts_("\r\nGC play qb: loading quantum-burst (MIT)\r\n");
  /* The launcher may have left FB2 on the scanout; park it on FB0 before the
     stage ring starts overwriting FB2. present() here uses the two-buffer
     protocol (gc_run_qb() clears triple_buffer). */
  present_wait();
  uint32_t park = V(0x10) == FB0 ? FB1 : FB0;
  blit(OP_FILL, 0, park, W, H, 4, STRIDE, 0xff000000u, 0, 0);
  (void)present(park);
  g_front = V(0x10);
  g_back = (g_front == FB0) ? FB1 : FB0;
  /* Black side bars on both buffers so the centred 320x224 area stays clean. */
  blit(OP_FILL, 0, g_back, W, H, 4, STRIDE, 0xff000000u, 0, 0);

  if (gc_inflate(_binary_qb_ship_z_bin_start, QB_BLOB_LEN(_binary_qb_ship_z_bin),
                 (void *)(uintptr_t)QB_ATLAS_SHIP, QB_SHIP_ARGB_BYTES, 0) != QB_SHIP_ARGB_BYTES)
    fail(0x74);
  if (gc_inflate(_binary_qb_title_z_bin_start, QB_BLOB_LEN(_binary_qb_title_z_bin),
                 (void *)(uintptr_t)QB_ATLAS_TITLE, QB_TITLE_ARGB_BYTES, 0) != QB_TITLE_ARGB_BYTES)
    fail(0x75);
  if (gc_inflate(_binary_qb_mine_z_bin_start, QB_BLOB_LEN(_binary_qb_mine_z_bin),
                 (void *)(uintptr_t)QB_ATLAS_MINE, QB_MINE_ARGB_BYTES, 0) != QB_MINE_ARGB_BYTES)
    fail(0x76);
  if (gc_inflate(_binary_qb_font_z_bin_start, QB_BLOB_LEN(_binary_qb_font_z_bin),
                 (void *)(uintptr_t)QB_FONT_ADDR, QB_FONT_ARGB_BYTES, 0) != QB_FONT_ARGB_BYTES)
    fail(0x77);

  uint32_t stage_z   = QB_BLOB_LEN(_binary_qb_stage_z_bin);
  uint32_t stage_pal = QB_BLOB_LEN(_binary_qb_stage_pal_bin);
  if (stage_pal != 256u * 4u) fail(0x72);
  copy_to_ddr((uint32_t)(uintptr_t)qb_stage_pal, _binary_qb_stage_pal_bin_start, stage_pal);
  if (gc_inflate(_binary_qb_stage_z_bin_start, stage_z, qb_stage_idx,
                 (uint32_t)QB_MAP_W * (uint32_t)QB_MAP_H, 0) != (int)(QB_MAP_W * QB_MAP_H))
    fail(0x73);
  qb_ring_filled = 0;
  qb_ring_last_cam = 0;
  g_mapX = g_mapY = 0;
  memset(g_text, 0, sizeof(g_text));
  g_mapOn = 0;
  g_fadeLeft = 0;
  g_joyPrev = 0;
  g_joyState = 0;
  g_joyHandler = 0;
  qb_exit = 0;
  qb_frames = 0;
  SPR_init();
  sync_cache(); barrier();
  puts_("GC qb: art ready\r\n");
}
