// HAL implementation: maps the SGDK surface used by quantum-burst onto the
// Ti60 command engine. The RISC-V core only submits commands:
//   - the stage background is ONE op=2 copy per frame (pre-rendered map asset)
//   - each visible sprite is ONE op=3 color-key blit
//   - VDP_resetScreen is one op=1 fill
#include "genesis.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT + (o))
#define V(o) REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))
#define M(o) REG(0xf9000e00u + (o))
#define GPIO_IN REG(SYSTEM_GPIO_0_IO_CTRL)

#define FB0 0x00100000u
#define FB1 0x00230000u
#define STRIDE 2560u

// Geneis screen 320x224 shown 1:1, centred on the 640x480 output.
#define QB_SCREEN_W 320
#define QB_SCREEN_H 224
#define QB_OFFSET_X 160
#define QB_OFFSET_Y 128

// Pre-rendered 1664x384 ARGB stage map, uploaded once with send_asset.py.
#define QB_MAP_BASE 0x00400000u
#define QB_MAP_W 1664u
#define QB_MAP_H 384u

#include "soc.h"

void qbPlatformInit(void);

static uint32_t tick_(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }
static void barrier_(void) { __asm__ volatile("fence iorw,iorw" ::: "memory"); }
static void putc_(char c) { while (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 16) & 255) == 0) {} REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)c; }
static void puts_(const char* s) { while (*s) putc_(*s++); }
static void hex_(uint32_t v) { for (int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]); }

static void cmd(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                uint32_t ss, uint32_t color, uint32_t key, uint32_t alpha) {
  B(8) = 2; B(12) = op; B(16) = src; B(20) = dst; B(24) = w; B(28) = h;
  B(32) = ss; B(36) = STRIDE; B(40) = color; B(64) = key; B(68) = alpha;
  barrier_(); B(8) = 1;
  uint32_t t = tick_();
  while (!(B(4) & 2)) if ((uint32_t)(tick_() - t) > 200000000u) { puts_("CMD TIMEOUT\r\n"); for (;;) {} }
  if (B(4) & 4) { puts_("CMD ERR code="); hex_(B(0x34)); puts_("\r\n"); for (;;) {} }
}
static void fill(uint32_t fb, int x, int y, int w, int h, uint32_t c) {
  if (w <= 0 || h <= 0) return;
  cmd(1, 0, fb + (uint32_t)y * STRIDE + (uint32_t)x * 4, (uint32_t)w, (uint32_t)h, 4, c, 0, 255);
}

static uint32_t g_back, g_front;
static uint32_t g_mapX, g_mapY;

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
bool SPR_isVisible(const Sprite* s, SpriteVisibility v) { return s && ((s->visible ? VISIBLE : HIDDEN) == v); }
void SPR_update(void) { /* drawing happens in SYS_doVBlankProcess */ }

static uint32_t g_sprDrawn;
static int32_t g_spr0x, g_spr0y;

static void drawSprites(void) {
  uint32_t n = 0;
  g_spr0x = -999; g_spr0y = -999;
  for (int i = 0; i < MAX_SPRITES; i++) {
    Sprite* s = &g_sprites[i];
    if (!s->used || !s->visible || !s->def) continue;
    const SpriteDefinition* d = s->def;
    if (s->anim >= d->rows || s->frame >= d->cols) continue;
    int sx = QB_OFFSET_X + s->x;
    int sy = QB_OFFSET_Y + s->y;
    if (sx + d->frameW <= 0 || sy + d->frameH <= 0) continue;
    if (sx >= 640 || sy >= 480) continue;
    uint32_t sheetW = (uint32_t)d->frameW * d->cols;
    uint32_t off = ((uint32_t)s->anim * d->frameH * sheetW + (uint32_t)s->frame * d->frameW) * 4u;
    const u32* base = s->vflip ? d->atlasF : d->atlas;
    cmd(3, (uint32_t)(uintptr_t)base + off,
        g_back + (uint32_t)sy * STRIDE + (uint32_t)sx * 4,
        d->frameW, d->frameH, sheetW * 4u, 0, 0, 255);
    if (n == 0) { g_spr0x = sx; g_spr0y = sy; }
    n++;
  }
  g_sprDrawn = n;
}

// ---------------------------------------------------------------- map (background)
static Map g_map;
static u8 g_mapOn;
Map* MAP_create(const void* def, u16 plane, u16 attr) { (void)def; (void)plane; (void)attr; return &g_map; }
void MAP_scrollTo(Map* m, s32 x, s32 y) {
  (void)m;
  if (x < 0) x = 0; if (y < 0) y = 0;
  if (x > (s32)(QB_MAP_W - QB_SCREEN_W)) x = QB_MAP_W - QB_SCREEN_W;
  if (y > (s32)(QB_MAP_H - QB_SCREEN_H)) y = QB_MAP_H - QB_SCREEN_H;
  g_mapX = (uint32_t)x; g_mapY = (uint32_t)y;
  g_mapOn = 1;
}
void MAP_release(Map* m) { (void)m; }

static void drawStage(void) {
  cmd(2, QB_MAP_BASE + g_mapY * QB_MAP_W * 4u + g_mapX * 4u,
      g_back + (uint32_t)QB_OFFSET_Y * STRIDE + (uint32_t)QB_OFFSET_X * 4u,
      QB_SCREEN_W, QB_SCREEN_H, QB_MAP_W * 4u, 0, 0, 255);
}

// ---------------------------------------------------------------- text plane + fades
// VDP_drawText lives on a plane in the original: characters stay until cleared,
// so they are recorded here and re-blitted every frame from the 8x8 font atlas
// (one op=3 per character, transparent background).
#include "sprites.h"
#define MAX_TEXT 128
static struct { s16 x, y; u8 ch; } g_text[MAX_TEXT];
static int g_textN;

void VDP_drawText(const char* text, u16 x, u16 y) {
  int px = (int)x * 8, py = (int)y * 8;
  for (const char* p = text; *p; p++, px += 8) {
    if (g_textN >= MAX_TEXT) break;
    g_text[g_textN].x = (s16)px; g_text[g_textN].y = (s16)py; g_text[g_textN].ch = (u8)*p;
    g_textN++;
  }
}
void VDP_clearText(u16 x, u16 y, u16 w) {
  (void)x; (void)w;
  int row = (int)y * 8;
  for (int i = 0; i < g_textN; ) {
    if (g_text[i].y == row) g_text[i] = g_text[--g_textN];
    else i++;
  }
}
static void drawText(void) {
  for (int i = 0; i < g_textN; i++) {
    int c = g_text[i].ch;
    if (c < QB_FONT_FIRST || c > 126) continue;
    int sx = QB_OFFSET_X + g_text[i].x, sy = QB_OFFSET_Y + g_text[i].y;
    if (sx < 0 || sy < 0 || sx + 8 > 640 || sy + 8 > 480) continue;
    cmd(3, (uint32_t)(uintptr_t)QB_FONT_ATLAS + (uint32_t)(c - QB_FONT_FIRST) * 256u,
        g_back + (uint32_t)sy * STRIDE + (uint32_t)sx * 4, 8, 8, 32, 0, 0, 255);
  }
}

// Palette data is baked into the ARGB atlases, so these are inert.
const u16 palette_black[16] = {0};
void PAL_setPalette(u16 pal, const u16* data, u16 dma) { (void)pal; (void)data; (void)dma; }
void PAL_setColor(u16 index, u16 color) { (void)index; (void)color; }

// Palette fades: the ARGB atlases are already baked, so a fade only drives the
// frame counters the game's animation loops wait on; the white flash used by the
// menu is approximated by filling the game area white for its duration.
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
// The game's init() calls VDP_init() first, so that is where the board's
// display path is brought up.
void VDP_init(void) { qbPlatformInit(); }
void VDP_setScreenWidth320(void) {}
void VDP_setScreenHeight224(void) {}
void VDP_setScreenHeight240(void) {}
u16 VDP_getScreenWidth(void) { return QB_SCREEN_W; }
u16 VDP_getScreenHeight(void) { return QB_SCREEN_H; }
void VDP_resetScreen(void) {
  fill(g_back, 0, 0, 640, 480, 0xff000000u);
  g_mapOn = 0;
  g_textN = 0;
}
void VDP_showFPS(bool a, u16 x, u16 y) { (void)a; (void)x; (void)y; }
void VDP_showCPULoad(u16 x, u16 y) { (void)x; (void)y; }

// ---------------------------------------------------------------- input (board keys)
#define KEY_LEFT 1u
#define KEY_RIGHT 2u
#define KEY_FIRE 4u

static u16 g_joyPrev;
static void (*g_joyHandler)(u16 joy, u16 changed, u16 state);
static u8 g_injectFrames;   // 'S' over UART presses START/A for a few frames
static u8 g_inject;

u16 JOY_readJoypad(u16 joy) {
  (void)joy;
  if (g_inject) return BUTTON_A;   // 'S' mimics a KEY3 press (fire / menu start)
  uint32_t k = (~GPIO_IN) & 7u;
  u16 state = 0;
  if (k & KEY_LEFT) state |= BUTTON_LEFT;
  if (k & KEY_RIGHT) state |= BUTTON_RIGHT;
  // KEY3 is fire only: on the original pad START pauses the game, and we have
  // no fourth button, so the menu accepts A as "start" (see qb/src patches).
  if (k & KEY_FIRE) state |= BUTTON_A;
  return state;
}
void JOY_setEventHandler(void (*handler)(u16 joy, u16 changed, u16 state)) { g_joyHandler = handler; }

// ---------------------------------------------------------------- frame present
void SYS_doVBlankProcess(void) {
  // Development convenience: 'R' on the UART jumps back to the on-chip
  // bootloader so a new image can be sent without reprogramming the FPGA;
  // 'S' briefly presses START/A so the menu can be driven from the host.
  if (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 24) & 0xff) != 0u) {
    char c = (char)(REG(SYSTEM_UART_0_IO_CTRL) & 0xff);
    if (c == 'R') ((void (*)(void))(uintptr_t)0xf9000000u)();
    if (c == 'S') g_injectFrames = 4;
  }
  g_inject = g_injectFrames ? 1 : 0;
  if (g_injectFrames) g_injectFrames--;
  if (g_joyHandler) {
    u16 state = JOY_readJoypad(JOY_1);
    u16 changed = state ^ g_joyPrev;
    g_joyPrev = state;
    g_joyHandler(JOY_1, changed, state);
  }
  if (g_mapOn) drawStage();
  else fill(g_back, QB_OFFSET_X, QB_OFFSET_Y, QB_SCREEN_W, QB_SCREEN_H, 0xff000000u);
  drawSprites();
  drawText();
  if (g_fadeLeft) {
    if (g_fadeMode == 1) fill(g_back, QB_OFFSET_X, QB_OFFSET_Y, QB_SCREEN_W, QB_SCREEN_H, 0xffffffffu);
    else if (g_fadeMode == 2) fill(g_back, QB_OFFSET_X, QB_OFFSET_Y, QB_SCREEN_W, QB_SCREEN_H, 0xff000000u);
  }
  barrier_();
  V(8) = g_back; barrier_(); V(12) = 1;
  uint32_t t = tick_();
  while (V(4) & 2) if ((uint32_t)(tick_() - t) > 100000000u) { puts_("PRESENT TIMEOUT\r\n"); for (;;) {} }
  uint32_t tmp = g_front; g_front = g_back; g_back = tmp;

  static uint32_t frames;
  frames++;
  M(0) = 0x0dd00004u; M(4) = frames;
  if ((frames % 120u) == 0u) {
    puts_("QB frame="); hex_(frames);
    puts_(" SCAN="); hex_(V(0x14));
    puts_(" UF="); hex_(V(0x18));
    puts_(" AXIE="); hex_(V(0x1c));
    puts_(" MAP="); hex_((g_mapY << 16) | g_mapX);
    puts_(" MAPON="); hex_(g_mapOn);
    puts_(" MCK="); {
      const volatile u32* m = (const volatile u32*)(uintptr_t)QB_MAP_BASE;
      u32 s = 0;
      for (int k = 0; k < 4096; k++) s += m[k];
      hex_(s);
    }
    puts_(" TXT="); hex_((uint32_t)g_textN);
    puts_(" SPR="); hex_(g_sprDrawn);
    for (int i = 0; i < MAX_SPRITES; i++) {
      if (!g_sprites[i].used) continue;
      puts_(" ["); hex_((uint32_t)i);
      puts_(":"); hex_((uint32_t)(g_sprites[i].x & 0xffff));
      puts_(","); hex_((uint32_t)(g_sprites[i].y & 0xffff));
      puts_(","); hex_(g_sprites[i].anim);
      puts_("."); hex_(g_sprites[i].frame);
      puts_(g_sprites[i].visible ? ".V" : ".H");
      puts_("]");
    }
    puts_("\r\n");
  }
}

void SYS_die(const char* location, const char* message) {
  puts_("SYS_die: "); puts_(location ? location : "?"); puts_(" "); puts_(message ? message : "?"); puts_("\r\n");
  for (;;) {}
}

// logging is disabled on the frame path (the game logs every state iteration)
void log(const char* fmt, ...) { (void)fmt; }

// ---------------------------------------------------------------- minimal libc
void* memcpy(void* dst, const void* src, unsigned n) {
  u8* d = (u8*)dst; const u8* s = (const u8*)src;
  while (n--) *d++ = *s++;
  return dst;
}
void* memset(void* dst, int c, unsigned n) {
  u8* d = (u8*)dst;
  while (n--) *d++ = (u8)c;
  return dst;
}
unsigned strlen(const char* s) { unsigned n = 0; while (s[n]) n++; return n; }
int sprintf(char* dst, const char* fmt, ...) { (void)dst; (void)fmt; return 0; }

// SGDK's approximated distance (copied verbatim, MIT) - the actors use it for
// collision and homing.
u32 getApproximatedDistance(s32 dx, s32 dy) {
  u32 mn, mx;
  if (dx < 0) dx = -dx;
  if (dy < 0) dy = -dy;
  if (dx < dy) { mn = dx; mx = dy; } else { mn = dy; mx = dx; }
  return ((mx << 8) + (mx << 3) - (mx << 4) - (mx << 1) +
          (mn << 7) - (mn << 5) + (mn << 3) - (mn << 1)) >> 8;
}

// ---- first-fit allocator: the game mallocs actors/mines as they spawn ----
#define HEAP_SIZE (96u * 1024u)
typedef struct blk { struct blk* next; u32 size; u32 free; } blk_t;
static u8 g_heap[HEAP_SIZE] __attribute__((aligned(8)));
static blk_t* g_head;

static void heapInit(void) {
  g_head = (blk_t*)g_heap;
  g_head->next = 0;
  g_head->size = HEAP_SIZE - sizeof(blk_t);
  g_head->free = 1;
}

void* malloc(unsigned n) {
  if (!g_head) heapInit();
  n = (n + 7u) & ~7u;
  for (blk_t* b = g_head; b; b = b->next) {
    if (b->free && b->size >= n) {
      if (b->size >= n + sizeof(blk_t) + 8u) {
        blk_t* s = (blk_t*)((u8*)b + sizeof(blk_t) + n);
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
  blk_t* b = (blk_t*)((u8*)p - sizeof(blk_t));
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
void qbPlatformInit(void) {
  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107;
  REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;
  puts_("QB: waiting for DDR calibration and HDMI PLL...\r\n");
  uint32_t t0 = tick_();
  while (!(B(4) & 8) || !(V(4) & 4)) {
    if ((uint32_t)(tick_() - t0) > 200000000u) { puts_("QB: DDR/PLL timeout\r\n"); break; }
  }
  g_front = FB0; g_back = FB1;
  fill(g_front, 0, 0, 640, 480, 0xff000000u);
  fill(g_back, 0, 0, 640, 480, 0xff000000u);
  V(8) = g_front; barrier_(); V(12) = 1;
  puts_("QB platform up: 320x224 game area at (160,128)\r\n");
}

uint32_t qbFrameCount(void) { return M(4); }
void qbSetFrameCount(uint32_t f) { M(4) = f; }
