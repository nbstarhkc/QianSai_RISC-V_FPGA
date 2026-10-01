// Survivors - the ecs-survivors port for the Ti60 RISC-V + FPGA board.
//
// The upstream game (ptidejteam/ecs-survivors, GPL-3.0) renders:
//   * the "Dungeon" layer of sampleMap.tmx at scale 3 (48 px tiles, tmxlite
//     flips applied per its create_tilemap_system) as the world backdrop;
//     tiles flagged collide in the tileset become static colliders, so walls
//     and the outer void block movement;
//   * the player, ghosts and daggers as the game's own 16x16 textures at
//     scale 3 (48 px), circle colliders r=24 (dagger r=18).
// This port mirrors that 1:1 on the blit engine. The engine's command
// validator (rtl/blit_dma.v) caps one command at 2048x2048 pixels, strides at
// 65532 B and DMA windows at DDR 0x1000000, so the 6144x3072 backdrop cannot
// live as one prerendered image; instead the world is kept as the game's own
// data (MAP_TILES cell table) and painted the way Tiled draws it: a camera
// move repaints the visible window tile by tile (~154 x 48 px colour-key
// blits, ~13 us each measured), and a stationary frame only re-blits the
// 1-4 tiles under each entity's old rectangle. Movement uses the upstream
// constants (player 300 px/s, ghost 25, dagger 150, damage 2, ghost hp 10 /
// 2 XP, spawner interval by level). The RISC-V core never writes a pixel.
#include <stdint.h>
#include "soc.h"
#include "ecs_sprites.h"
#include "ecs_tiles.h"
#include "vs_zh.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT + (o))
#define V(o) REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))
#define M(o) REG(0xf9000e00u + (o))
#define GPIO_IN REG(SYSTEM_GPIO_0_IO_CTRL)

#define FB0 0x00100000u
#define FB1 0x00230000u
#define FB2 0x00480000u          // third buffer: the loop never waits on the scanout
// Two rendered map windows (the view, without sprites) in DDR below the engine's
// 16 MiB source limit; the camera scroll is a copy + two thin tile strips.
#define MAPWIN0 0x00600000u
#define MAPWIN1 0x00800000u
#define WSTRIDE (W * 4u)
#define NFB 3
#define STRIDE 2560u
#define W 640
#define H 480
#define WORLD_W (MAP_W * TILE_PX)
#define WORLD_H (MAP_H * TILE_PX)
// One world unit = one screen pixel: the map is 128x64 tiles of 32 px, so the
// 640x480 panel shows 20x15 tiles - wider than the official 800x600 window
// (16.7x12.5) while every length keeps the official *tile-relative* ratio
// (radii, speeds and contact distances are 2/3 of the 48-unit originals, which
// is exactly what a 32 px tile implies - see tmp/patch_scale2x.py).
#define VIEW_W W                    // world units visible horizontally
#define VIEW_H H                    // and vertically
static inline int w2s(int32_t v) { return (int)v; }   // identity: world == screen
#define TILE_ASTRIDE (TILE_ATLAS_COLS * TILE_PX * 4u)

extern const unsigned char _binary_ecs_atlas_bin_start[];
extern const unsigned char _binary_qb_font_bin_start[];
#define ATLAS ((uint32_t)(uintptr_t)_binary_ecs_atlas_bin_start)
#define FONT  ((uint32_t)(uintptr_t)_binary_qb_font_bin_start)
#define TILES TILE_ATLAS_ADDR

#define MAX_ENEMY 220
#define ENEMY_CAP 120                // tuned from the on-board 60 fps measurement
#define MAX_SHOT 90
#define MAX_FX 10

// ---- the dagger's upgrade pool: exactly the upstream level-up menu ----------
// (game_scene.h option buttons -> add_*/increment_* on the projectile prefab)
enum { UP_PIERCE = 0, UP_CHAIN, UP_MULTI, UP_BOUNCE, UP_SPLIT };
static int prc_lvl, chn_lvl, mpl_lvl, bnc_lvl, spl_lvl;   // stacks, 0 = absent
static int fire_timer = 60;                               // Cooldown{1.0s}: one attack

typedef struct {
  int32_t x, y;                  // world coordinates (upstream scale-3 pixels)
  int16_t vx, vy;
  int16_t ox, oy;                // last painted screen rectangle, per buffer
  uint8_t dw, dh;
  uint8_t hp, type, act, drawn[NFB];
  uint8_t extra2;                 // pending TakeDamage (applied once per frame)
  uint8_t extra;                 // pierce left, or gem value, or fx life
  uint8_t bnc, prc, spl;         // upgrade stacks: bounce / pierce / split
  uint8_t chn;                   // chain jumps left (mutually exclusive with prc upstream)
  uint8_t rot;                   // dagger sprite direction, 0..15 (22.5 deg each)
  uint8_t hit[8], nhit;          // enemies already hit (the upstream Pierce/Chain/Split hits sets)
  uint16_t life;                 // shots: DestroyAfterTime 15 s counted in frames
  int16_t acc;                   // sub-pixel movement accumulator (1/16 px)
  int16_t accy;                  // shot y-axis fraction accumulator
} ent_t;

static ent_t enemies[MAX_ENEMY], shots[MAX_SHOT], fx[MAX_FX], pl;
static ent_t mark, arw;                 // player marker (ring) and chevron

// ---- player / progression ----
static int playerX = 1533, playerY = 867, face = 1;    // the game's spawn (2300,1300) at 32 px/tile
static int regen_t;                        // RegenHealth{1.0f}: +1 hp per second
static int hp = 150, maxhp = 150, iframes;               // Health{150,150}
// Experience{1, 0, 10}: xp and threshold in milli-units so the upstream float
// threshold *1.2 steps stay exact with integer math (10000 -> 12000 -> 14400 ...)
static int level_n = 1, xp_m, xp_thr_m = 10000, kills;
static int nopt;                           // options offered by the open level-up menu
static int spawn_ok, spawn_fail;           // spawner diagnostics
static uint32_t frame, spawn_cd;
static int state, sel, dead_t;                   // state: 0 title 1 play 2 levelup 3 dead
static int in_l, in_r, in_u, in_d, in_dash, autoplay = 1, ai_t;
static uint32_t g_back, g_front;
static int g_buf, g_drawn, g_cmds, fbi;   // g_buf == fbi: the buffer being drawn
static uint32_t vframes;                 // presented frames (menus included)
static uint32_t g_eng;                   // engine busy cycles this window (all batches)
static uint32_t g_eng5, g_eng6, g_eng7;  // ... split by batch op (5=key,6=copy,7=fill)
static uint32_t g_p1, g_p2, g_p3, g_p4;   // update() phase cycles: enemies/separation/shots/rest
static uint32_t vdrop;                    // presents the scanout refused (pending / bad base)
static uint32_t g_n5, g_n6, g_n7;        // entries submitted per op
static uint32_t bench_wall_blit, bench_eng_blit, bench_wall_fill, bench_eng_fill,
                bench_wall_band, bench_eng_band;   // startup cost breakdown
static uint32_t bench_wall_blit_live, bench_eng_blit_live, bench_wall_fill_live,
                bench_eng_fill_live, bench_wall_band_live, bench_eng_band_live;
static int bench_live_done;
static int opts[6];

// ---------------------------------------------------------------- low level
static uint32_t tick_(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }
static void barrier_(void) { __asm__ volatile("fence iorw,iorw" ::: "memory"); }
// Bounded wait: if nobody is draining the serial port the FTDI buffer backs up
// and the TX FIFO never frees. A diagnostic print must never hang the game, so
// drop the byte after a short spin instead of blocking forever.
static void putc_(char c) {
  uint32_t n = 0;
  while (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 16) & 255) == 0) {
    if (++n > 200000u) return;                 // ~ms: give up, drop the byte
  }
  REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)c;
}
static void puts_(const char* s) { while (*s) putc_(*s++); }
static void hex_(uint32_t v) { for (int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]); }

static int err_n;                       // rejected-command counter
static int show_stats;                  // our counters: hidden by default (serial 'I' toggles)
static uint32_t key_min = 0xFFFFFFFFu, key_max = 0;   // raw GPIO since the last report
static uint32_t key_min0 = 0xFFFFFFFFu, key_max0 = 0; // raw GPIO since reset (never cleared)
static uint32_t key_last;                             // last raw register, for edge logging
// Hand the finished buffer to the scanout. The base/present mailboxes refuse a
// write while the previous present is still pending, so wait (bounded) for the
// ack first and read the base back: a dropped base silently repeats the previous
// frame on screen, which is exactly the flicker the triple buffering must avoid.
static void present(uint32_t base) {
  uint32_t t = tick_();
  while (V(4) & 2) if ((uint32_t)(tick_() - t) > 333333u) break;   // <= ~5 ms
  V(8) = base; barrier_(); V(12) = 1;
  if (V(8) != base) vdrop++;
}
static void cmd_ds(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                   uint32_t ss, uint32_t ds, uint32_t color, uint32_t key, uint32_t alpha) {
  B(8) = 2; B(12) = op; B(16) = src; B(20) = dst; B(24) = w; B(28) = h;
  B(32) = ss; B(36) = ds; B(40) = color; B(64) = key; B(68) = alpha;
  barrier_(); B(8) = 1;
  g_cmds++;
  uint32_t t = tick_();
  while (!(B(4) & 2)) if ((uint32_t)(tick_() - t) > 200000000u) { puts_("CMD TIMEOUT\r\n"); for (;;) {} }
  if (B(4) & 4) {                      // reject and carry on: a bad command
    err_n++;                           // must never freeze the whole game
    if (err_n < 8) {
      puts_("CMD ERR code="); hex_(B(0x34)); puts_(" op="); hex_(op);
      puts_(" src="); hex_(src); puts_(" dst="); hex_(dst);
      puts_(" w="); hex_(w); puts_(" h="); hex_(h);
    }
  }
}
static void cmd(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                uint32_t ss, uint32_t color, uint32_t key, uint32_t alpha) {
  cmd_ds(op, src, dst, w, h, ss, STRIDE, color, key, alpha);
}

// ---------------------------------------------------------------- batched blits
// The engine's op=5/6/7 take a DDR table of {src,dst,w,h} entries and blit them
// back to back inside ONE command, so the ~11 APB register writes (measured at
// ~30 us per command on this board) are paid once per layer instead of once per
// sprite. Every blit a frame needs is recorded here; a change of op/stride/
// colour closes the open run and submits it, which keeps the drawing order
// exactly what the immediate-command version produced.
#define DL_MAX 1200                       // entries per frame (worst case ~640)
#define DESCBUF 0x00C00000u               // DDR scratch for the tables, < 16 MiB
static uint32_t dl_src[DL_MAX], dl_dst[DL_MAX], dl_w[DL_MAX], dl_h[DL_MAX];
static int dl_n;                          // entries recorded this frame
static int dl_run_n;                      // entries in the open run
static uint32_t dl_op, dl_ss, dl_ds, dl_color, dl_maxw, dl_maxh;

// The core caches DDR writes, so the descriptor table must be written back
// before the engine reads it (0x500F is the same flush the bootloader uses).
static void sync_cache(void) { __asm__ volatile(".word 0x500F\nfence" ::: "memory"); }

static void cmd_batch(uint32_t op, uint32_t table, uint32_t n, uint32_t w, uint32_t h,
                      uint32_t ss, uint32_t ds, uint32_t color) {
  B(8) = 2; B(12) = op; B(16) = table; B(20) = n; B(24) = w; B(28) = h;
  B(32) = ss; B(36) = ds; B(40) = color; B(64) = 0; B(68) = 255;
  barrier_(); B(8) = 1;
  g_cmds++;
  uint32_t t = tick_();
  while (!(B(4) & 2)) if ((uint32_t)(tick_() - t) > 200000000u) { puts_("BATCH TIMEOUT\r\n"); for (;;) {} }
  g_eng += B(0x2c);                      // busy cycles of this batch (per command)
  if (B(4) & 4) {
    err_n++;
    if (err_n < 8) {
      puts_("BATCH ERR code="); hex_(B(0x34)); puts_(" op="); hex_(op);
      puts_(" n="); hex_(n); puts_(" w="); hex_(w); puts_(" h="); hex_(h);
      puts_(" ss="); hex_(ss); puts_(" ds="); hex_(ds); puts_("\r\n");
    }
  }
}

static void dl_flush_run(void) {
  if (!dl_run_n) return;
  int first = dl_n - dl_run_n;
  uint32_t* t = (uint32_t*)(uintptr_t)(DESCBUF + (uint32_t)first * 16u);
  for (int i = first; i < dl_n; i++) {
    t[0] = dl_src[i]; t[1] = dl_dst[i]; t[2] = dl_w[i]; t[3] = dl_h[i];
    t += 4;
  }
  sync_cache();
  int n = dl_run_n;
  cmd_batch(dl_op, DESCBUF + (uint32_t)first * 16u, (uint32_t)n,
            dl_maxw, dl_maxh, dl_ss, dl_ds, dl_color);
  uint32_t c = B(0x2c);
  if (dl_op == 5)      { g_eng5 += c; g_n5 += (uint32_t)n; }
  else if (dl_op == 6) { g_eng6 += c; g_n6 += (uint32_t)n; }
  else                 { g_eng7 += c; g_n7 += (uint32_t)n; }
  dl_run_n = 0;
}

// op: 5 = colour-key blit, 6 = copy, 7 = solid fill (src ignored). key/alpha are
// 0/255 everywhere in this game, so they are constant for the whole batch.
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
  if (dl_n >= DL_MAX) return;             // defensive: drop, never overrun
  dl_src[dl_n] = src; dl_dst[dl_n] = dst; dl_w[dl_n] = w; dl_h[dl_n] = h;
  dl_n++; dl_run_n++;
}

static void dl_submit(void) { dl_flush_run(); dl_n = 0; }
static const ecs_sprite_t* spr(int id) { return &ECS_SPRITES[id]; }
static int32_t cam_x, cam_y;             // view top-left in world coordinates
static int title_t, unlocked = 1;        // title countdown; species pool
static int32_t bcx[NFB], bcy[NFB];       // camera each buffer was painted with
static int32_t camfx, camfy;
static int32_t plvx, plvy;   // player velocity, 1/16 px/frame             // camera target in 1/256 px (Vector2Lerp upstream)
static uint32_t mapwin;                  // the window the view is composed from
static int32_t wcx, wcy;                 // camera that window was rendered for
static int wvalid;                       // 0 until the window holds wcx/wcy
static int warm, force_full;             // menu warm-up frames / full repaint request
static uint32_t next_frame;              // CLINT deadline of the next 60 Hz frame

// Restore the bare map under a SCREEN rectangle: one copy out of the map window
// (the window always holds the current view, so screen == window coordinates).
static void map_restore_screen(int sx, int sy, int w, int h) {
  if (sx < 0 || sy < 0 || sx + w > W || sy + h > H) return;
  dl_add(6, WSTRIDE, STRIDE, 0,
         mapwin + (uint32_t)sy * WSTRIDE + (uint32_t)sx * 4u,
         g_back + (uint32_t)sy * STRIDE + (uint32_t)sx * 4u,
         (uint32_t)w, (uint32_t)h);
}
static void fill_rect(int x, int y, int w, int h, uint32_t c) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  dl_add(7, 4, STRIDE, c, 0,
         g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, (uint32_t)w, (uint32_t)h);
}
// Blit a sprite, clipped to the screen (the engine rejects out-of-bounds
// destinations, and 32 px sprites are often half off-screen at the edge).
static void blit_clip(int id, int sx, int sy) {
  const ecs_sprite_t* s = spr(id);
  int x0 = sx < 0 ? 0 : sx, y0 = sy < 0 ? 0 : sy;
  int x1 = sx + (int)s->w, y1 = sy + (int)s->h;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x0 >= x1 || y0 >= y1) return;
  dl_add(5, ECS_ATLAS_W * 4u, STRIDE, 0,
      ATLAS + (uint32_t)(s->y + (y0 - sy)) * ECS_ATLAS_W * 4u + (uint32_t)(x0 - sx) * 4u,
      g_back + (uint32_t)y0 * STRIDE + (uint32_t)x0 * 4u,
      (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));
  g_drawn++;
}
// Hybrid rendering: after a camera move the whole view is repainted; while the
// camera stands still each entity only erases its own previous rectangle.
static void ent_erase(ent_t* e) {
  (void)e;
  if (!e->drawn[g_buf]) return;
  map_restore_screen(e->ox, e->oy, e->dw, e->dh);   // same camera: screen rect only
  e->drawn[g_buf] = 0;
}
static void ent_enemy(int id, ent_t* e) {
  const ecs_sprite_t* s = spr(id);
  int sx = w2s(e->x - cam_x) - s->w / 2, sy = w2s(e->y - cam_y) - s->h / 2;
  ent_erase(e);
  int bar = e->hp < 10;                       // the bar exists once damaged
  int x0 = sx < 0 ? 0 : sx, y0 = sy < 0 ? 0 : sy;
  int x1 = sx + (int)s->w, y1 = sy + (int)s->h;
  if (bar && sy - 9 < y0) y0 = sy - 9;        // include the bar row in the erase rect
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x0 >= x1 || y0 >= y1) return;
  e->ox = (int16_t)x0; e->oy = (int16_t)y0;
  e->dw = (uint8_t)(x1 - x0); e->dh = (uint8_t)(y1 - y0);
  e->drawn[g_buf] = 1;
  blit_clip(id, sx, sy);
  if (bar) {
    int bw = 33, bx = sx + (int)s->w / 2 - bw / 2, by = sy - 8;
    if (by >= 0 && bx >= 0 && bx + bw <= W) {
      fill_rect(bx, by, bw, 7, 0xff2a1a1au);
      int fw = bw * e->hp / 10;
      if (fw > 0) fill_rect(bx, by, fw, 7, 0xff50e070u);
    }
  }
}
static void ent_center(int id, ent_t* e) {
  const ecs_sprite_t* s = spr(id);
  int sx = w2s(e->x - cam_x) - s->w / 2, sy = w2s(e->y - cam_y) - s->h / 2;
  ent_erase(e);
  int x0 = sx < 0 ? 0 : sx, y0 = sy < 0 ? 0 : sy;
  int x1 = sx + (int)s->w, y1 = sy + (int)s->h;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x0 >= x1 || y0 >= y1) return;      // fully off-screen
  e->ox = (int16_t)x0; e->oy = (int16_t)y0;
  e->dw = (uint8_t)(x1 - x0); e->dh = (uint8_t)(y1 - y0);
  e->drawn[g_buf] = 1;
  blit_clip(id, sx, sy);
}
// A flat-coloured puff in world coordinates.

// ---- the world: the game's own level, painted tile by tile ----------------
// repaint_window() draws the visible window the way create_tilemap_system
// draws the layer: every cell gets its tile bitmap (x3, tmxlite flips baked
// into the atlas) at (x*48, y*48). ~154 blits, only on camera moves.
static void blit_tile_win(int x0, int y0, int x1, int y1);
// Paint the window's world rect [wcx,wcy)+WxH from the map tiles (one blit per
// cell, clipped to the window) - the expensive path, used on a jump or at boot.
static void mapwin_build(void) {
  dl_add(7, 4, WSTRIDE, MAP_VOID_BGRA, 0, mapwin, W, H);            // void base
  int cx0 = (int)(wcx / TILE_PX), cy0 = (int)(wcy / TILE_PX);
  int cx1 = (int)((wcx + W - 1) / TILE_PX), cy1 = (int)((wcy + H - 1) / TILE_PX);
  for (int cy = cy0; cy <= cy1; cy++)
    for (int cx = cx0; cx <= cx1; cx++) {
      if (cx < 0 || cy < 0 || cx >= MAP_W || cy >= MAP_H) continue;   // outside: stale is fine
      unsigned v = MAP_TILES[cy * MAP_W + cx];
      int px = (int)((v - 1) % TILE_ATLAS_COLS) * TILE_PX, py = (int)((v - 1) / TILE_ATLAS_COLS) * TILE_PX;
      int sx = (int)((int32_t)cx * TILE_PX - wcx), sy = (int)((int32_t)cy * TILE_PX - wcy);
      int x0 = sx < 0 ? -sx : 0, y0 = sy < 0 ? -sy : 0;
      int x1 = TILE_PX, y1 = TILE_PX;
      if (sx + TILE_PX > W) x1 = W - sx;
      if (sy + TILE_PX > H) y1 = H - sy;
      if (x0 >= x1 || y0 >= y1) continue;
      dl_add(5, TILE_ASTRIDE, WSTRIDE, 0,
             TILES + (uint32_t)(py + y0) * TILE_ASTRIDE + (uint32_t)(px + x0) * 4u,
             mapwin + (uint32_t)(sy + y0) * WSTRIDE + (uint32_t)(sx + x0) * 4u,
             (uint32_t)(x1 - x0), (uint32_t)(y1 - y0));
    }
}
// Move the window to (ncx,ncy): copy the overlap from the previous window, then
// paint only the exposed strips from the tiles. A jump bigger than a third of
// the view rebuilds instead (cheaper than many strips).
static void mapwin_scroll(int32_t ncx, int32_t ncy) {
  uint32_t prev = mapwin;
  uint32_t next = (prev == MAPWIN0) ? MAPWIN1 : MAPWIN0;
  int32_t dx = ncx - wcx, dy = ncy - wcy;
  if (!wvalid || dx <= -W || dx >= W || dy <= -H || dy >= H) {
    mapwin = next; wcx = ncx; wcy = ncy; wvalid = 1;
    mapwin_build();
    return;
  }
  // 1) the overlapping region, from the window we are leaving
  int cw = W - (dx < 0 ? -dx : dx), ch = H - (dy < 0 ? -dy : dy);
  int ssx = dx > 0 ? dx : 0, ssy = dy > 0 ? dy : 0;      // in the old window
  int dsx = dx < 0 ? -dx : 0, dsy = dy < 0 ? -dy : 0;    // in the new window
  if (cw > 0 && ch > 0)
    dl_add(6, WSTRIDE, WSTRIDE, 0,
           prev + (uint32_t)ssy * WSTRIDE + (uint32_t)ssx * 4u,
           next + (uint32_t)dsy * WSTRIDE + (uint32_t)dsx * 4u,
           (uint32_t)cw, (uint32_t)ch);
  // 2) the exposed strips, repainted from the tiles straight into the new window
  mapwin = next; wcx = ncx; wcy = ncy; wvalid = 1;
  if (dx > 0) {                                          // right strip
    int tx = W - dx;
    for (int cy = 0; cy < H; cy += TILE_PX) blit_tile_win(tx, cy, tx + dx, cy + TILE_PX);
  } else if (dx < 0) {
    for (int cy = 0; cy < H; cy += TILE_PX) blit_tile_win(0, cy, -dx, cy + TILE_PX);
  }
  if (dy > 0) {                                          // bottom strip
    int ty = H - dy;
    for (int tx = 0; tx < W; tx += TILE_PX) blit_tile_win(tx, ty, tx + TILE_PX, ty + dy);
  } else if (dy < 0) {
    for (int tx = 0; tx < W; tx += TILE_PX) blit_tile_win(tx, 0, tx + TILE_PX, -dy);
  }
}
// Blit the tiles covering the window rect [x0,y0)-(x1,y1) into the window itself
static void blit_tile_win(int x0, int y0, int x1, int y1) {
  int cx0 = (int)((wcx + x0) / TILE_PX), cx1 = (int)((wcx + x1 - 1) / TILE_PX);
  int cy0 = (int)((wcy + y0) / TILE_PX), cy1 = (int)((wcy + y1 - 1) / TILE_PX);
  for (int cy = cy0; cy <= cy1; cy++)
    for (int cx = cx0; cx <= cx1; cx++) {
      if (cx < 0 || cy < 0 || cx >= MAP_W || cy >= MAP_H) continue;
      unsigned v = MAP_TILES[cy * MAP_W + cx];
      int px = (int)((v - 1) % TILE_ATLAS_COLS) * TILE_PX, py = (int)((v - 1) / TILE_ATLAS_COLS) * TILE_PX;
      int sx = (int)((int32_t)cx * TILE_PX - wcx), sy = (int)((int32_t)cy * TILE_PX - wcy);
      int a0 = sx < x0 ? x0 - sx : 0, b0 = sy < y0 ? y0 - sy : 0;
      int a1 = TILE_PX, b1 = TILE_PX;
      if (sx + TILE_PX > x1) a1 = x1 - sx;
      if (sy + TILE_PX > y1) b1 = y1 - sy;
      if (a0 >= a1 || b0 >= b1) continue;
      dl_add(5, TILE_ASTRIDE, WSTRIDE, 0,
             TILES + (uint32_t)(py + b0) * TILE_ASTRIDE + (uint32_t)(px + a0) * 4u,
             mapwin + (uint32_t)(sy + b0) * WSTRIDE + (uint32_t)(sx + a0) * 4u,
             (uint32_t)(a1 - a0), (uint32_t)(b1 - b0));
    }
}

static void repaint_window(void) {
  if (wcx != cam_x || wcy != cam_y || !wvalid) mapwin_scroll(cam_x, cam_y);
  dl_add(6, WSTRIDE, STRIDE, 0, mapwin, g_back, W, H);   // the whole view, one entry
}

// ---- collision: the tileset's collide flags, like the upstream -----------
static int solid_cell(int cx, int cy) {
  if (cx < 0 || cy < 0 || cx >= MAP_W || cy >= MAP_H) return 1;   // beyond the map is void
  int i = cy * MAP_W + cx;
  return (MAP_SOLID[i >> 3] >> (i & 7)) & 1;
}
// circle (x,y,r) vs the solid tiles it overlaps (upstream: circle colliders
// against the merged tile rectangles)
static int circle_blocked(int32_t x, int32_t y, int r) {
  int cx0 = (int)((x - r) / TILE_PX), cx1 = (int)((x + r) / TILE_PX);
  int cy0 = (int)((y - r) / TILE_PX), cy1 = (int)((y + r) / TILE_PX);
  for (int cy = cy0; cy <= cy1; cy++)
    for (int cx = cx0; cx <= cx1; cx++) {
      if (!solid_cell(cx, cy)) continue;
      int32_t nx = x - (int32_t)cx * TILE_PX, ny = y - (int32_t)cy * TILE_PX;
      int32_t qx = nx < 0 ? 0 : (nx > TILE_PX ? TILE_PX : nx);
      int32_t qy = ny < 0 ? 0 : (ny > TILE_PX ? TILE_PX : ny);
      int32_t dx = nx - qx, dy = ny - qy;
      if (dx * dx + dy * dy < (int32_t)r * r) return 1;
    }
  return 0;
}
// axis-separated move: walls stop the axis that would penetrate (the upstream
// resolves the same collisions by pushing the circle out of the merged boxes)
static void move_actor(ent_t* e, int dx, int dy, int r) {
  if (dx && !circle_blocked(e->x + dx, e->y, r)) e->x += dx;
  if (dy && !circle_blocked(e->x, e->y + dy, r)) e->y += dy;
}

// 0 -> stamp the text on the bare map; otherwise fill the text's own 8-px band
// with that colour first. Text drawn over a panel/box must not show the world
// through the glyph gaps (the "letters on a map patch" bug).
static uint32_t hud_bg;
static void hud_text(int x, int y, const char* t) {
  int n = 0;
  for (const char* p = t; *p; p++) n++;
  if (n == 0) return;                 // a zero-width command is rejected by the engine
  if (x < 0 || y < 0 || x + n * 8 > W || y + 8 > H) return;
  if (hud_bg) fill_rect(x, y, n * 8, 8, hud_bg);
  else map_restore_screen(x, y, n * 8, 8);            // bare map behind the text, no boxes
  for (; *t; t++, x += 8) {
    int c = (unsigned char)*t;
    if (c < 32 || c > 126) continue;
    dl_add(5, 32u, STRIDE, 0, FONT + (uint32_t)(c - 32) * 256u,
        g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, 8, 8);
    g_drawn++;
  }
}
static void hud_num(int x, int y, uint32_t v, int digits) {
  char b[12];
  for (int i = digits - 1; i >= 0; i--) { b[i] = (char)('0' + (v % 10)); v /= 10; }
  b[digits] = 0;
  hud_text(x, y, b);
}
static void hud_bar(int x, int y, int w, int h, int pct, uint32_t bg, uint32_t fg) {
  fill_rect(x, y, w, h, bg);
  int fw = w * pct / 100;
  if (fw > 0) fill_rect(x, y, fw, h, fg);
}
// Chinese label text: 12x12 glyphs that live in the same atlas as the sprites, so
// each one is an ordinary colour-key blit. Numbers stay in the 8x8 ASCII font.
static void zh_text(int x, int y, const zh_str_t* s) {
  int w = s->n * ZH_W;
  if (x < 0 || y < 0 || x + w > W || y + ZH_W > H) return;
  if (hud_bg) fill_rect(x, y, w, ZH_W, hud_bg);
  else map_restore_screen(x, y, w, ZH_W);             // bare map behind the text, no boxes
  for (int i = 0; i < s->n; i++, x += ZH_W) {
    dl_add(5, ECS_ATLAS_W * 4u, STRIDE, 0,
        ATLAS + (uint32_t)ZH_Y[s->idx[i]] * ECS_ATLAS_W * 4u,
        g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, ZH_W, ZH_W);
    g_drawn++;
  }
}
static void zh_center(int y, const zh_str_t* s) { zh_text((W - s->n * ZH_W) / 2, y, s); }

// ---------------------------------------------------------------- game
static int rnd_state = 20260913;
static int rnd(void) { rnd_state = rnd_state * 1103515245 + 12345; return (rnd_state >> 16) & 0x7fff; }

static int alive_enemies(void) {
  int n = 0;
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) n++;
  return n;
}
// upstream spawner: a point just outside the view, re-rolled while it lands
// inside a collider (spawn_enemies_around_screen_system)
static void spawn_at(int32_t x, int32_t y) {
  if (alive_enemies() >= ENEMY_CAP) return;
  if (x < TILE_PX) x = TILE_PX;
  if (y < TILE_PX) y = TILE_PX;
  if (x > (int32_t)WORLD_W - TILE_PX) x = WORLD_W - TILE_PX;
  if (y > (int32_t)WORLD_H - TILE_PX) y = WORLD_H - TILE_PX;
  if (circle_blocked(x, y, 16)) return;
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    enemies[i].act = 1; enemies[i].type = ECS_GHOST;
    enemies[i].hp = 10; enemies[i].extra = 0; enemies[i].extra2 = 0;   // hp10 dmg1 exp2
    enemies[i].x = x; enemies[i].y = y;
    enemies[i].acc = 0;
    return;
  }
}
static void spawn_enemy(void) {
  if (alive_enemies() >= ENEMY_CAP) return;
  // spawn_enemies_around_screen_system: a random point in the view expanded by
  // 100 px on every side, re-rolled while it lands inside a collider. A thin
  // ring outside the view would never resolve in a small room (the walls sit
  // just past the screen edge), which starved the spawner completely.
  for (int tries = 0; tries < 16; tries++) {
    int32_t x = cam_x - 100 + rnd() % (VIEW_W + 200);
    int32_t y = cam_y - 100 + rnd() % (VIEW_H + 200);
    if (x < TILE_PX || y < TILE_PX || x > (int32_t)WORLD_W - TILE_PX || y > (int32_t)WORLD_H - TILE_PX) {
      spawn_fail++;
      continue;
    }
    if (circle_blocked(x, y, 16)) { spawn_fail++; continue; }
    spawn_at(x, y);
    spawn_ok++;
    return;
  }
}
static int pick_option(void);
// give_experience_system: the award goes straight to the player; crossing the
// threshold levels up once, heals to full, grows the threshold by 1.2 and opens
// the pick-a-behaviour menu
static void give_xp(int award) {
  xp_m += award * 1000;
  if (xp_m >= xp_thr_m) {
    xp_m -= xp_thr_m;
    xp_thr_m = xp_thr_m * 6 / 5;            // threshold *= 1.2
    level_n++;
    hp = maxhp;                             // level up restores full health
    state = 2; sel = 0;
    warm = 2; force_full = 1;               // freeze the world onto both buffers
    pick_option();
  }
}
static void kill_enemy(int j) {
  kills++;
  give_xp(2);            // the upstream enemy prefab: OnDeathEffect GiveExperience{player, 2}
  enemies[j].act = 0;
}
static int pick_option(void) {
  // the upstream menu shows every button: +1 Pierce, +1 Chain, +1 Projectile,
  // +1 Bounce and (until used) "Projectiles can split"
  int n = 0;
  opts[n++] = UP_PIERCE; opts[n++] = UP_CHAIN;
  opts[n++] = UP_MULTI;  opts[n++] = UP_BOUNCE;
  if (!spl_lvl) opts[n++] = UP_SPLIT;
  nopt = n;
  return n;
}
// add_*/increment_* semantics: each pick adds the component (first stack sets
// the component's own starting value) or increments an existing one; Pierce and
// Chain replace each other (add_pierce removes Chain and vice versa)
static void apply_option(int o) {
  if (o == UP_PIERCE)      { chn_lvl = 0; prc_lvl = prc_lvl ? prc_lvl + 1 : 2; }
  else if (o == UP_CHAIN)  { prc_lvl = 0; chn_lvl = chn_lvl ? chn_lvl + 1 : 2; }
  else if (o == UP_BOUNCE) { bnc_lvl = bnc_lvl ? bnc_lvl + 1 : 2; }
  else if (o == UP_MULTI)  { mpl_lvl++; }
  else if (o == UP_SPLIT)  { spl_lvl = 1; }
}
// The single attack: the dagger, rebuilt from fire_projectile_system.
//   target   = nearest enemy by squared distance, capped at 1000 px (1e6)
//   rot      = the sprite angle the game sets: atan2(dx, -dy), clockwise-positive
//   velocity = normalize(target-pos)*150 px/s   (here 1/16 px per frame = 40)
//   fan      = MultiProj: count = 2+n, spread = min(30+15n,150); the upstream
//              offset formula makes every step exactly 15 deg with a 7.5 deg
//              half-step for even counts, so a 48-entry 7.5 deg table is exact
static const int16_t SIN7[48] = {
       0,   2139,   4240,   6270,   8192,   9974,  11585,  12998,  14189,  15137,  15826,  16244,
   16384,  16244,  15826,  15137,  14189,  12998,  11585,   9974,   8192,   6270,   4240,   2139,
       0,  -2139,  -4240,  -6270,  -8192,  -9974, -11585, -12998, -14189, -15137, -15826, -16244,
  -16384, -16244, -15826, -15137, -14189, -12998, -11585,  -9974,  -8192,  -6270,  -4240,  -2139,
};
static const int16_t COS7[48] = {
   16384,  16244,  15826,  15137,  14189,  12998,  11585,   9974,   8192,   6270,   4240,   2139,
       0,  -2139,  -4240,  -6270,  -8192,  -9974, -11585, -12998, -14189, -15137, -15826, -16244,
  -16384, -16244, -15826, -15137, -14189, -12998, -11585,  -9974,  -8192,  -6270,  -4240,  -2139,
       0,   2139,   4240,   6270,   8192,   9974,  11585,  12998,  14189,  15137,  15826,  16244,
};

static int32_t isqrt32(int32_t v) {                 // integer sqrt, v >= 0
  if (v <= 0) return 0;
  int32_t x = v, y = (x + 1) / 2;
  while (y < x) { x = y; y = (x + v / x) / 2; }
  return x;
}
// nearest of 16 flight directions: the one with the largest dot product, which
// is exactly the closest angle (used to pick the pre-rotated dagger sprite)
static int dir_bucket(int32_t vx, int32_t vy) {
  static const int16_t DX[16] = {0, 383, 707, 924, 1000, 924, 707, 383, 0, -383, -707, -924, -1000, -924, -707, -383};
  static const int16_t DY[16] = {-1000, -924, -707, -383, 0, 383, 707, 924, 1000, 924, 707, 383, 0, -383, -707, -924};
  int best = 0; int32_t bd = -(1 << 30);
  for (int k = 0; k < 16; k++) {
    int32_t d = DX[k] * vx + DY[k] * vy;
    if (d > bd) { bd = d; best = k; }
  }
  return best;
}
// rotate a velocity by a clockwise (raylib-positive) angle, 7.5 deg per step
static void rot_vec(int32_t* vx, int32_t* vy, int step7) {
  int k = step7 % 48; if (k < 0) k += 48;
  int32_t x = *vx, y = *vy;
  *vx = (x * COS7[k] - y * SIN7[k]) >> 14;
  *vy = (x * SIN7[k] + y * COS7[k]) >> 14;
}
static int shot_seen(const ent_t* s, int j) {
  for (int k = 0; k < s->nhit; k++) if (s->hit[k] == (uint8_t)j) return 1;
  return 0;
}
static void shot_mark(ent_t* s, int j) {
  if (s->nhit < 8) s->hit[s->nhit++] = (uint8_t)j;
  else {                 // ring full: drop the oldest
    for (int k = 0; k < 7; k++) s->hit[k] = s->hit[k + 1];
    s->hit[7] = (uint8_t)j;
  }
}
static void shot_spawn(int32_t x, int32_t y, int32_t vx, int32_t vy,
                       uint8_t prc, uint8_t chn, uint8_t bnc, uint8_t spl) {
  for (int i = 0; i < MAX_SHOT; i++) if (!shots[i].act) {
    shots[i].act = 1; shots[i].type = ECS_DAGGER;
    shots[i].life = 900;                        // DestroyAfterTime 15 s at 60 fps
    shots[i].hp = 2;                            // Damage{2}
    shots[i].x = x; shots[i].y = y;
    shots[i].vx = (int16_t)vx; shots[i].vy = (int16_t)vy;
    shots[i].acc = shots[i].accy = 0;
    shots[i].prc = prc; shots[i].chn = chn; shots[i].bnc = bnc; shots[i].spl = spl;
    shots[i].nhit = 0;
    shots[i].rot = (uint8_t)dir_bucket(vx, vy);
    return;
  }
}
static void fire_dagger(void) {
  int best = -1;
  int32_t bd = 1000000;                          // the upstream shortest_distance_sqr seed (1000 px)
  for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
    int32_t dx = enemies[j].x - playerX, dy = enemies[j].y - playerY;
    int32_t d = dx * dx + dy * dy;
    if (d < bd) { bd = d; best = j; }
  }
  if (best < 0) return;                          // target_pos == pos -> no shot
  int32_t dx = enemies[best].x - playerX, dy = enemies[best].y - playerY;
  int32_t len = isqrt32(dx * dx + dy * dy);
  if (len == 0) return;
  int32_t vx = dx * 27 / len;   // 150 px/s in 48-unit space = 100 px/s here, 1/16 px/frame
  int32_t vy = dy * 27 / len;
  int cnt = mpl_lvl ? 2 + mpl_lvl : 1;               // add_multiproj {2,30} + increment
  int spread = mpl_lvl ? (30 + 15 * mpl_lvl > 150 ? 150 : 30 + 15 * mpl_lvl) : 0;
  for (int i = -cnt / 2; i < (cnt + 1) / 2; i++) {
    // upstream: angle = i*(spread/count) + (count even ? spread/count/2 : 0);
    // the multiplicities make this i*15 deg, plus 7.5 when the count is even
    int step7 = i * 2 + (cnt % 2 == 0 ? 1 : 0);
    int32_t vvx = vx, vvy = vy;
    if (spread) rot_vec(&vvx, &vvy, step7);
    shot_spawn(playerX, playerY, vvx, vvy,
               (uint8_t)prc_lvl, (uint8_t)chn_lvl, (uint8_t)bnc_lvl, (uint8_t)spl_lvl);
  }
}
// shot_hit: one dagger against enemy j, exactly the upstream collided systems.
// Damage 2 always; a first-time hit on a pierce dagger counts down and can end
// it; chain jumps to the nearest not-yet-hit enemy; split emits two children at
// +-90 deg, after which the original dies like any plain dagger.
static void shot_hit(int i, int j) {
  ent_t* s = &shots[i];
  if (shot_seen(s, j)) return;                    // the upstream removes the pair and returns
  shot_mark(s, j);
  // TakeDamage accumulates; the health is applied once per frame (take_damage_system)
  enemies[j].extra2 = (uint8_t)(enemies[j].extra2 + s->hp);
  if (s->prc) {                                   // Pierce: later hits still allowed
    s->prc--;
    if (s->prc == 0) s->act = 0;                  // upstream destroys when the count goes below 0
    return;
  }
  if (s->chn) {                                   // Chain: jump to the next target
    s->chn--;
    int nb = -1; int32_t bd = 1000000;
    for (int k = 0; k < MAX_ENEMY; k++) if (enemies[k].act && !shot_seen(s, k)) {
      int32_t dx = enemies[k].x - s->x, dy = enemies[k].y - s->y;
      int32_t d = dx * dx + dy * dy;
      if (d < bd) { bd = d; nb = k; }
    }
    if (nb >= 0) {
      int32_t dx = enemies[nb].x - s->x, dy = enemies[nb].y - s->y;
      int32_t len = isqrt32(dx * dx + dy * dy);
      if (len > 0) {
        s->vx = (int16_t)(dx * 27 / len);
        s->vy = (int16_t)(dy * 27 / len);
        s->rot = (uint8_t)dir_bucket(s->vx, s->vy);
      }
      return;                                     // jumped: keep flying
    }
    s->act = 0;                                   // nobody left to chain to
    return;
  }
  if (s->spl) {                                   // Split: two plain daggers at +-90 deg
    int32_t lx = s->vx, ly = s->vy, rx = s->vx, ry = s->vy;
    rot_vec(&lx, &ly, -12);
    rot_vec(&rx, &ry, 12);
    shot_spawn(s->x, s->y, lx, ly, 0, 0, 0, 0);
    shot_spawn(s->x, s->y, rx, ry, 0, 0, 0, 0);
  }
  s->act = 0;                                     // plain / bounce / split daggers die on hit
}
static void reset_game(void) {
  for (int i = 0; i < MAX_ENEMY; i++) enemies[i].act = 0;
  for (int i = 0; i < MAX_SHOT; i++) shots[i].act = 0;
  for (int i = 0; i < MAX_FX; i++) fx[i].act = 0;
  playerX = 1533; playerY = 867; face = 1;     // the game's spawn (2300,1300) at 32 px/tile
  // the upstream spawn overlaps the wall trim row; its physics depenetrates the
  // circle on the first tick - we take the nearest free spot instead
  camfx = playerX * 256; camfy = playerY * 256;   // start snapped, then lag
  if (circle_blocked(playerX, playerY, 16)) {
    int best = 1 << 30, bx = playerX, by = playerY;
    for (int cy = 0; cy < MAP_H; cy++)
      for (int cx = 0; cx < MAP_W; cx++) {
        int32_t wx = (int32_t)cx * TILE_PX + TILE_PX / 2, wy = (int32_t)cy * TILE_PX + TILE_PX / 2;
        if (circle_blocked(wx, wy, 16)) continue;
        int d = (wx - 1533) * (wx - 1533) + (wy - 867) * (wy - 867);
        if (d < best) { best = d; bx = wx; by = wy; }
      }
    playerX = bx; playerY = by;
  }
  prc_lvl = 0; chn_lvl = 0; mpl_lvl = 0; bnc_lvl = 0; spl_lvl = 0;
  fire_timer = 60;
  title_t = 0; unlocked = 1;
  force_full = 1; warm = 2;
  hp = 150; maxhp = 150;                    // the game's Health{150,150}
  level_n = 1; xp_m = 0; xp_thr_m = 10000; kills = 0; iframes = 90;   // threshold 10
  regen_t = 0;
  key_min0 = 0xFFFFFFFFu; key_max0 = 0;
  frame = 0; spawn_cd = 30; spawn_ok = 0; spawn_fail = 0;
  sel = 0; dead_t = 0;
}
static void enter_title(void) {
  reset_game();
  state = 0;
  warm = 2; force_full = 1;
}

static void player_hit(int dmg) {
  if (iframes) return;
  hp -= dmg;
  iframes = 40;
  if (hp <= 0) { hp = 0; state = 3; dead_t = 0; }
}

// ---------------------------------------------------------------- input
// Board keys: KEY1/KEY2 walk, KEY3 dashes (a short invulnerable burst). The UART
// adds full four-way control for a serial terminal, and until any serial byte
// arrives an attract-mode AI plays by itself (and is the way this build is
// measured without a human at the board).
static int uart_get(void) {                 // non-blocking RX, -1 when empty
  if ((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 24) == 0) return -1;
  return (int)(REG(SYSTEM_UART_0_IO_CTRL) & 0xff);
}
static void ai_think(void) {
  int bx = 0, by = 0, nearest = 1 << 30;
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    int32_t dx = playerX - enemies[i].x, dy = playerY - enemies[i].y;
    int32_t d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (d < nearest) nearest = d;
    if (d < 150) { bx += (dx > 0) - (dx < 0); by += (dy > 0) - (dy < 0); }
  }
  in_l = in_r = in_u = in_d = in_dash = 0;
  if (nearest < 70) {                       // kite away from the horde
    if (bx > 0) in_l = 1; else if (bx < 0) in_r = 1;
    if (by > 0) in_u = 1; else if (by < 0) in_d = 1;
    if (nearest < 40) in_dash = 1;
  } else if (nearest < (1 << 30)) {         // otherwise keep the horde in reach
    int32_t tx = 0, ty = 0;
    for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) { tx += enemies[i].x; ty += enemies[i].y; }
    int n = alive_enemies();
    if (n) {
      tx /= n; ty /= n;
      if (tx < playerX - 6) in_l = 1; else if (tx > playerX + 6) in_r = 1;
      if (ty < playerY - 6) in_u = 1; else if (ty > playerY + 6) in_d = 1;
    }
  }
  if (state == 2) in_dash = ((++ai_t % 90) < 4);   // hard pause: pick after 1.5 s
}
// Screenshot: dump the displayed frame (2x downsampled, BGR bytes) over UART.
static void screenshot(void) {
  const volatile uint8_t* fb = (const volatile uint8_t*)(uintptr_t)g_front;
  puts_("\nSHOT\n");
  for (uint32_t y = 0; y < 240; y++)
    for (uint32_t x = 0; x < 320; x++) {
      uint32_t i = (y * 2) * STRIDE + (x * 2) * 4;
      putc_(fb[i]); putc_(fb[i + 1]); putc_(fb[i + 2]);
    }
  puts_("\nENDS\n");
}

static uint32_t key_raw(void) { return (~GPIO_IN) & 0xFu; }   // 1 = pressed (active low)
static void read_input(void) {
  uint32_t rawr = GPIO_IN & 0xFu;     // the register itself, for the diagnostic
  if (rawr < key_min) key_min = rawr;
  if (rawr > key_max) key_max = rawr;
  if (rawr < key_min0) key_min0 = rawr;
  if (rawr > key_max0) key_max0 = rawr;
  if (rawr != key_last) {             // every change gets a line, whenever it happens
    puts_("KEY reg="); hex_(rawr); puts_(" pressed="); hex_(key_raw()); putc_(13); putc_(10);
    key_last = rawr;
  }
  uint32_t raw = (~GPIO_IN) & 0xFu;   // KEY1=up KEY2=left KEY3=down KEY4=right
  in_u = (int)(raw & 1u);
  in_l = (int)((raw >> 1) & 1u);
  in_d = (int)((raw >> 2) & 1u);
  in_r = (int)((raw >> 3) & 1u);
  in_dash = 0;
  int c;
  while ((c = uart_get()) >= 0) {
    if (c == 'P' || c == 'p') { screenshot(); continue; }
    if (c == 'R' || c == 'r')             // dev: jump back to the on-chip
      ((void (*)(void))(uintptr_t)0xf9000000u)();   // UART bootloader
    if (c == 'I' || c == 'i') { show_stats = !show_stats; force_full = 1; }
    if (c == 'K' || c == 'k') {
      puts_("KEYREG="); hex_(GPIO_IN & 0xFu); puts_(" pressed="); hex_(key_raw()); puts_("\r\n");
    }
    autoplay = 0;                            // any serial byte takes over control
    if (c == 'a' || c == 'A') in_l = 1;
    else if (c == 'd' || c == 'D') in_r = 1;
    else if (c == 'w' || c == 'W') in_u = 1;
    else if (c == 's' || c == 'S') in_d = 1;
    else if (c == ' ' || c == '\r' || c == '\n' || c == 'f' || c == 'F') in_dash = 1;
  }
  if (raw) autoplay = 0;                 // any board key hands control to the human
  if (autoplay) ai_think();
  else in_dash = 0;
}

// ---------------------------------------------------------------- update
static int nem, nshot;                    // live pools after compaction
// Pack the live pools to the front of their arrays. The D-cache is 4 KB and one
// ent_t is ~40 B, so striding over 220 slots made the O(n^2) ghost separation
// and the dagger-vs-ghost scan cache-miss bound (measured 4.4 ms/frame at 16
// ghosts, ~74 cycles per pair test). Indices a dagger stored in its Pierce/Chain
// hit set are remapped so it keeps tracking the ghosts it already hit.
static void compact_pools(void) {
  uint8_t map[MAX_ENEMY];
  int k = 0;
  for (int i = 0; i < MAX_ENEMY; i++) map[i] = 0;
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    if (k != i) enemies[k] = enemies[i];
    map[i] = (uint8_t)k;
    k++;
  }
  for (int i = k; i < MAX_ENEMY; i++) enemies[i].act = 0;
  nem = k;
  k = 0;
  for (int i = 0; i < MAX_SHOT; i++) if (shots[i].act) {
    if (k != i) shots[k] = shots[i];
    k++;
  }
  for (int i = k; i < MAX_SHOT; i++) shots[i].act = 0;
  nshot = k;
  for (int i = 0; i < nshot; i++)
    for (int h = 0; h < shots[i].nhit; h++) shots[i].hit[h] = map[shots[i].hit[h]];
}

static void update(void) {
  compact_pools();
  read_input();
  if (state == 0) {                    // animated title; 5 s idle hands over to the AI
    title_t++;
    if (in_l || in_r || in_u || in_d || in_dash) { autoplay = 0; reset_game(); state = 1; return; }
    if (title_t > 300) { autoplay = 1; reset_game(); state = 1; return; }
    return;
  }
  if (state == 2) {                    // level-up: hard pause while choosing
    if (in_l) { sel = (sel + nopt - 1) % nopt; }
    if (in_r) { sel = (sel + 1) % nopt; }
    if (in_u || in_d || in_dash) { apply_option(opts[sel]); state = 1; iframes = 20; force_full = 1; }
    return;
  }
  if (state == 3) {                    // dead
    if (++dead_t > 240 || in_u || in_d || in_l || in_r || in_dash) enter_title();
    return;
  }
  frame++;
  // update_velocity_system + update_position_system: desired = input * Speed{300}
  // (=200 px/s here, 53 in 1/16 px/frame); velocity lerps at AccelerationSpeed{15}
  // * dt = 1/4 per frame; position advances by velocity * dt.
  int dirx = (in_r ? 1 : 0) - (in_l ? 1 : 0);
  int diry = (in_d ? 1 : 0) - (in_u ? 1 : 0);
  plvx += ((int32_t)dirx * 53 - plvx) / 4;
  plvy += ((int32_t)diry * 53 - plvy) / 4;
  if (plvx > -1 && plvx < 1) plvx = 0;
  if (plvy > -1 && plvy < 1) plvy = 0;
  pl.acc = (int16_t)(pl.acc + plvx);
  pl.accy = (int16_t)(pl.accy + plvy);
  int mvx = pl.acc >> 4, mvy = pl.accy >> 4;
  pl.acc = (int16_t)(pl.acc & 15);
  pl.accy = (int16_t)(pl.accy & 15);
  if (mvx || mvy) {
    pl.x = playerX; pl.y = playerY;
    move_actor(&pl, mvx, mvy, 16);                 // circle r=16, walls block
    playerX = pl.x; playerY = pl.y;
  }
  if (mvx) face = mvx > 0 ? 1 : -1;
  if (iframes) iframes--;
  // update_and_begin_camera_mode_system: target = Vector2Lerp(target, player,
  // dt * 2) - an exponential catch-up (1/30 per frame at 60 Hz), so the player
  // has a moving range inside the frame instead of being nailed to the centre.
  // No clamping either: the official camera follows the player past the level
  // edge, which is why the void is visible there.
  camfx += (playerX * 256 - camfx) / 30;
  camfy += (playerY * 256 - camfy) / 30;
  cam_x = (camfx >> 8) - VIEW_W / 2;
  cam_y = (camfy >> 8) - VIEW_H / 2;

  // spawn pressure ramps well past the kill rate so the horde saturates at
  // ENEMY_CAP - that ceiling is the number this demo exists to measure
  // upstream spawner: one enemy per spawn tick just outside the view, re-rolled
  // while the point lands inside a collider; the interval shrinks per level:
  // interval = max(0.0167s, BASE - 2*level/100) with BASE = 1 s
  if (--spawn_cd == 0) {
    spawn_enemy();
    int iv = 60 - (120 * (int)level_n) / 100;
    spawn_cd = iv < 1 ? 1 : iv;
  }

  // enemies: walk at the player, touch damage, walls block, ghosts separate
  uint32_t c0 = tick_();
  for (int i = 0; i < nem; i++) if (enemies[i].act) {
    if (enemies[i].x < cam_x - 200 || enemies[i].x > cam_x + VIEW_W + 200 ||
        enemies[i].y < cam_y - 200 || enemies[i].y > cam_y + VIEW_H + 200) {
      enemies[i].act = 0;            // fell too far behind: recycle, as the official game does
      continue;
    }
    // upstream follow_target_system: velocity = normalize(target-pos)*speed(25),
    // with StoppingDistance 16 - ghosts ring the player
    int32_t dx = playerX - enemies[i].x, dy = playerY - enemies[i].y;
    int32_t adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    if (dist > 11) {
      // update_velocity_system: desired = normalize(target-pos) * Speed{25}
      // (=17 px/s at 32 px/tile), velocity lerps at AccelerationSpeed{5}*dt = 1/12
      // per frame, position advances by velocity * dt
      int32_t st = adx > ady ? adx : ady;
      int32_t wantx = st ? dx * 17 / st : 0, wanty = st ? dy * 17 / st : 0;
      enemies[i].vx = (int16_t)(enemies[i].vx + (wantx - enemies[i].vx) / 12);
      enemies[i].vy = (int16_t)(enemies[i].vy + (wanty - enemies[i].vy) / 12);
      enemies[i].acc = (int16_t)(enemies[i].acc + enemies[i].vx);
      enemies[i].accy = (int16_t)(enemies[i].accy + enemies[i].vy);
      int mx = enemies[i].acc >> 4, my = enemies[i].accy >> 4;
      enemies[i].acc = (int16_t)(enemies[i].acc & 15);
      enemies[i].accy = (int16_t)(enemies[i].accy & 15);
      move_actor(&enemies[i], mx, my, 16);
    }
    int32_t pdx = enemies[i].x - playerX, pdy = enemies[i].y - playerY;
    if (pdx * pdx + pdy * pdy < 32 * 32) {          // r16 + r16 touch
      player_hit(1);
      // push the ghost back out along the contact direction (collision resolution)
      move_actor(&enemies[i], pdx > 0 ? 2 : -2, pdy > 0 ? 2 : -2, 16);
    }
  }
  // ghost-vs-ghost separation: the upstream enemy_filter includes enemies, so
  // the horde rings the player instead of stacking into one blob
  uint32_t c1 = tick_();
  for (int i = 0; i < nem; i++) if (enemies[i].act)
    for (int j = i + 1; j < nem; j++) if (enemies[j].act) {
      int32_t dx = enemies[j].x - enemies[i].x, dy = enemies[j].y - enemies[i].y;
      if (dx > 31 || dx < -31 || dy > 31 || dy < -31) continue;
      int32_t d2 = dx * dx + dy * dy;
      if (d2 >= 32 * 32 || d2 == 0) continue;
      // push each ghost apart on the dominant axis, walls permitting
      int32_t sx = 0, sy = 0;
      if (dx * dx >= dy * dy) sx = dx >= 0 ? 2 : -2; else sy = dy >= 0 ? 2 : -2;
      move_actor(&enemies[i], -sx, -sy, 16);
      move_actor(&enemies[j], sx, sy, 16);
    }

  // the single dagger attack: Cooldown{1.0f, 1}, first shot immediately
  if (--fire_timer <= 0) { fire_timer = 60; fire_dagger(); }

  // shots: 150 px/s in 1/16 px steps; walls destroy a dagger (or reflect it
  // while it still has Bounce stacks) - projectile_*_collided_system
  uint32_t c2 = tick_();
  for (int i = 0; i < nshot; i++) if (shots[i].act) {
    if (--shots[i].life == 0) { shots[i].act = 0; continue; }   // DestroyAfterTime
    // vx/vy are 1/16 px per frame (150 px/s upstream = 40): accumulate and
    // apply the whole part, keeping the fraction
    shots[i].acc = (int16_t)(shots[i].acc + shots[i].vx);
    shots[i].x += shots[i].acc >> 4;
    shots[i].acc = (int16_t)(shots[i].acc & 15);
    shots[i].accy = (int16_t)(shots[i].accy + shots[i].vy);
    shots[i].y += shots[i].accy >> 4;
    shots[i].accy = (int16_t)(shots[i].accy & 15);
    if (shots[i].x < 8 || shots[i].x > (int32_t)WORLD_W - 8 || shots[i].y < 8 || shots[i].y > (int32_t)WORLD_H - 8) {
      shots[i].act = 0; continue;
    }
    if (circle_blocked(shots[i].x, shots[i].y, 12)) {
      // walls: Bounce reflects (Vector2Reflect off the box normal, which is
      // axis-aligned here) and counts down; otherwise the dagger dies
      if (shots[i].bnc) {
        int blocked_x = circle_blocked(shots[i].x - shots[i].vx, shots[i].y, 12);
        int blocked_y = circle_blocked(shots[i].x, shots[i].y - shots[i].vy, 12);
        if (blocked_x) shots[i].vx = -shots[i].vx;
        if (blocked_y) shots[i].vy = -shots[i].vy;
        if (!blocked_x && !blocked_y) { shots[i].vx = -shots[i].vx; shots[i].vy = -shots[i].vy; }
        shots[i].rot = (uint8_t)dir_bucket(shots[i].vx, shots[i].vy);
        shots[i].bnc--;
        continue;
      }
      shots[i].act = 0; continue;
    }
    for (int j = 0; j < nem; j++) if (enemies[j].act) {
      int32_t dx = enemies[j].x - shots[i].x, dy = enemies[j].y - shots[i].y;
      if (dx * dx + dy * dy < 28 * 28) {               // the dagger r12 + ghost r16
        shot_hit(i, j);
        if (!shots[i].act) break;
      }
    }
  }

  uint32_t c3 = tick_();
  g_p1 += c1 - c0; g_p2 += c2 - c1; g_p3 += c3 - c2;
  // take_damage_system: apply the accumulated TakeDamage once per frame
  for (int i = 0; i < nem; i++) if (enemies[i].act && enemies[i].extra2) {
    uint8_t d = enemies[i].extra2;
    enemies[i].extra2 = 0;
    enemies[i].hp = (uint8_t)(enemies[i].hp > d ? enemies[i].hp - d : 0);
    if (!enemies[i].hp) kill_enemy(i);
  }

  // RegenHealth{1.0f}: health += rate*dt, i.e. one point per second
  if (++regen_t >= 60) { regen_t = 0; if (hp < maxhp) hp++; }

  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) if (--fx[i].extra == 0) fx[i].act = 0;
  g_p4 += tick_() - c3;
}

// ---------------------------------------------------------------- draw
static const zh_str_t* opt_zh(int o) {
  switch (o) {
    case UP_PIERCE: return &ZH_P1;      // 穿透+1
    case UP_MULTI:  return &ZH_P2;      // 多发+1
    case UP_BOUNCE: return &ZH_P3;      // 弹跳+1
    case UP_SPLIT:  return &ZH_P4;      // 分裂
    default:        return &ZH_P5;      // 连锁
  }
}
static void draw_hud(void) {
  // the upstream GUI: a 500x60 panel anchored bottom-centre holding a 400x20
  // experience bar and the "Level: N" label
  int px0 = (W - 500) / 2, py0 = H - 66;
  fill_rect(px0, py0, 500, 60, 0xff1a1a24u);
  fill_rect(px0, py0, 500, 2, 0xff505058u);
  hud_bg = 0xff1a1a24u;               // panel colour behind the panel's own text
  hud_text(px0 + 220, py0 + 6, "LEVEL"); hud_num(px0 + 220 + 40, py0 + 6, (uint32_t)level_n, 3);
  hud_bg = 0;
  int pct = xp_thr_m ? (int)((int32_t)xp_m * 100 / xp_thr_m) : 0;
  if (pct > 100) pct = 100;
  hud_bar(px0 + 50, py0 + 30, 400, 20, pct, 0xff202830u, 0xff58c8ffu);

  // optional instrumentation (serial 'I'): entity/ghost counts for the demo
  if (show_stats) {
    hud_bg = 0xff000000u;             // instrumentation strip: black card behind it
    fill_rect(4, 6, 96, 52, 0xff000000u);
    zh_text(6, 8, &ZH_LV); hud_num(6 + 2 * ZH_W + 4, 10, (uint32_t)level_n, 3);
    zh_text(6, 24, &ZH_ENEM); hud_num(6 + 2 * ZH_W + 4, 26, (uint32_t)alive_enemies(), 4);
    zh_text(6, 40, &ZH_SPR); hud_num(6 + 2 * ZH_W + 4, 42, (uint32_t)g_drawn, 4);
    uint32_t t = frame / 60u;
    hud_num(W - 40, 10, t / 60u, 2); hud_text(W - 24, 10, ":"); hud_num(W - 16, 10, t % 60u, 2);
    hud_bg = 0;
  }

  // health bar floats over the player, as in the reference game; skipped when it
  // would land in the top HUD band (the bar would keep clipping the bars/labels)
  int hw = 34, hx = w2s(playerX - cam_x) - hw / 2, hy = w2s(playerY - cam_y) - 28;  // screen coords
  if (hy > 26) hud_bar(hx, hy, hw, 4, hp * 100 / maxhp, 0xff501818u, 0xff54e070u);
}
static void draw(void) {
  g_drawn = 0; g_cmds = 0;
  int b = g_buf;
  int menu = (state != 1);
  int full = menu ? (warm > 0) : (bcx[b] != cam_x || bcy[b] != cam_y || force_full);
  if (menu && full) warm--;
  if (full) {
    repaint_window();
    for (int i = 0; i < MAX_ENEMY; i++) enemies[i].drawn[b] = 0;
    for (int i = 0; i < MAX_SHOT; i++) shots[i].drawn[b] = 0;
    for (int i = 0; i < MAX_FX; i++) fx[i].drawn[b] = 0;
    pl.drawn[b] = 0; mark.drawn[b] = 0; arw.drawn[b] = 0;
    bcx[b] = cam_x; bcy[b] = cam_y;
    force_full = 0;
  }
  int ents = (!menu) || (state == 2 && full) || (state == 0 && full);
  if (ents && !full) {
    // two passes: erase EVERY old rectangle first (dead + alive), then redraw
    // everything. Erasing per entity while drawing the next one cuts holes in
    // overlapping sprites - visible as colored fragments and trails in a horde.
    for (int i = 0; i < MAX_ENEMY; i++) ent_erase(&enemies[i]);
    for (int i = 0; i < MAX_SHOT; i++) ent_erase(&shots[i]);
    for (int i = 0; i < MAX_FX; i++) ent_erase(&fx[i]);
    ent_erase(&pl); ent_erase(&mark); ent_erase(&arw);
  }
  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) ent_center(fx[i].type, &fx[i]);
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) ent_enemy(enemies[i].type, &enemies[i]);
  for (int i = 0; i < MAX_SHOT; i++) if (shots[i].act) {
    ent_center(ECS_DAGGER + shots[i].rot, &shots[i]);   // pre-rotated 22.5 deg variants
  }

  // Which figure is the player's? Mark it: a bright ring at the feet plus a
  // chevron over the head, drawn before the sprite so it reads as "standing on it".
  if (ents && state != 3) {
    mark.x = playerX; mark.y = playerY + 12;
    ent_center(VS_MARK, &mark);
    arw.x = playerX; arw.y = playerY - 27;
    ent_center(VS_ARROW, &arw);
    pl.x = playerX; pl.y = playerY;         // draw() owns the player's sprite position
  }
  if (ents && state != 3 && (iframes == 0 || (frame & 4))) ent_center(ECS_PLAYER, &pl);

  if (state == 1 || state == 2) draw_hud();

  if (state == 0) {
    zh_center(132, &ZH_TITLE);
    hud_text(W / 2 - 132, 204, "KEY1-4: UP LEFT DOWN RIGHT");
    hud_text(W / 2 - 156, 228, "SERIAL: A/D/W/S MOVE, SPACE OK");
    zh_center(262, &ZH_START);
    zh_center(300, &ZH_GOAL);
    hud_text(W / 2 - 56, 344, "AUTO START IN");
    hud_num(W / 2 + 48, 344, (300u - title_t) / 60u + 1u, 1);
  } else if (state == 2) {
    zh_center(132, &ZH_LEVELUP);
    zh_center(152, &ZH_CHOOSE);
    for (int i = 0; i < nopt; i++) {
      int x = (W - nopt * 124 + 8) / 2 + i * 124, y = 200, w = 116, h = 80;
      uint32_t box = i == sel ? 0xff2b4a6au : 0xff202028u;
      fill_rect(x, y, w, h, box);
      fill_rect(x, y, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      fill_rect(x, y + h - 2, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      const zh_str_t* nm = opt_zh(opts[i]);
      hud_bg = box;
      zh_text(x + (w - (int)nm->n * ZH_W) / 2, y + 12, nm);
      if (i == sel) hud_text(x + (w - 72) / 2, y + 56, "KEY1=OK");
      hud_bg = 0;
    }
  } else if (state == 3) {
    zh_center(H / 2 - 40, &ZH_DIED);
    zh_center(H / 2 + 4, &ZH_RETRY);
  }
  dl_submit();          // every recorded layer, as a handful of op=5/6/7 batches
}

static const uint32_t fbs[NFB] = {FB0, FB1, FB2};
static void run_bench(int live) {
  // live=0: before the first present (display idle); live=1: mid-game, so the
  // scanout is reading the framebuffer at the same time. The difference is the
  // cost of sharing DDR with the display.
  const ecs_sprite_t* sp = &ECS_SPRITES[ECS_GHOST];
  uint32_t b0, b1;
  b0 = tick_();
  for (int i = 0; i < 200; i++)
    cmd(3, ATLAS + (uint32_t)sp->y * ECS_ATLAS_W * 4u,
        g_back + (uint32_t)(100 + (i & 15)) * STRIDE + 64u,
        sp->w, sp->h, ECS_ATLAS_W * 4u, 0, 0, 255);
  b1 = tick_();
  uint32_t wall = (b1 - b0) / 200u / 67u, eng = B(0x2c);
  if (live) { bench_wall_blit_live = wall; bench_eng_blit_live = eng; }
  else      { bench_wall_blit = wall; bench_eng_blit = eng; }
  b0 = tick_();
  for (int i = 0; i < 50; i++)
    cmd(2, TILES + 64u, g_back + 100u * STRIDE + 64u,
        256u, 16, TILE_ASTRIDE, 0, 0, 255);   // 256*4 <= the tile atlas stride (engine rule)
  b1 = tick_();
  wall = (b1 - b0) / 50u / 67u; eng = B(0x2c);
  if (live) { bench_wall_band_live = wall; bench_eng_band_live = eng; }
  else      { bench_wall_band = wall; bench_eng_band = eng; }
  b0 = tick_();
  for (int i = 0; i < 200; i++)
    cmd(1, 0, g_back + 100u * STRIDE + 64u, 1, 1, 4, 0xff00ff00u, 0, 255);
  b1 = tick_();
  wall = (b1 - b0) / 200u / 67u; eng = B(0x2c);
  if (live) { bench_wall_fill_live = wall; bench_eng_fill_live = eng; }
  else      { bench_wall_fill = wall; bench_eng_fill = eng; }
}

void main(void) {
  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107; REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;
  puts_("ECS SURVIVORS - faithful port of ptidejteam/ecs-survivors (GPL-3.0)\r\n");
  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) { puts_("ID FAIL\r\n"); for (;;) {} }

  // ---- one-time cost breakdown (firmware-only instrumentation) --------------
  // The engine keeps its own busy-cycle counter (reg 0x2c, cleared when a command
  // starts). Timing commands on the CPU and then reading that counter splits a
  // per-command cost into "engine busy" versus "CPU + APB submission", and
  // running it again mid-game adds the cost of sharing DDR with the scanout.
  g_back = FB1;
  run_bench(0);
  puts_("BENCH idle: blit_us="); hex_(bench_wall_blit);
  puts_(" blit_engc="); hex_(bench_eng_blit);
  puts_(" band_us="); hex_(bench_wall_band);
  puts_(" band_engc="); hex_(bench_eng_band);
  puts_(" fill_us="); hex_(bench_wall_fill);
  puts_(" fill_engc="); hex_(bench_eng_fill);
  puts_("\r\n");
  uint32_t t0 = tick_();
  while (!(B(4) & 8) || !(V(4) & 4)) if ((uint32_t)(tick_() - t0) > 200000000u) break;

  mapwin = MAPWIN0; wvalid = 0;
  fbi = 0; g_front = fbs[0]; g_back = fbs[0]; g_buf = 0;
  reset_game();
  cam_x = playerX - VIEW_W / 2;
  cam_y = playerY - VIEW_H / 2;
  if (cam_x < 0) cam_x = 0;
  if (cam_y < 0) cam_y = 0;
  if (cam_x > (int32_t)WORLD_W - VIEW_W) cam_x = WORLD_W - VIEW_W;
  if (cam_y > (int32_t)WORLD_H - VIEW_H) cam_y = WORLD_H - VIEW_H;
  for (int i = 0; i < NFB; i++) {         // seed all three buffers with the view
    g_back = fbs[i];
    g_buf = i;
    repaint_window();
    dl_submit();
    bcx[i] = cam_x; bcy[i] = cam_y;
  }
  g_front = fbs[0]; g_back = fbs[1]; g_buf = 1;
  present(g_front);
  enter_title();

  uint32_t tDrawSum = 0, tPresSum = 0, tUpdSum = 0, cmdSum = 0, engSum = 0, n = 0;
  uint32_t eng5Sum = 0, eng6Sum = 0, eng7Sum = 0, n5Sum = 0, n6Sum = 0, n7Sum = 0;
  uint32_t p1Sum = 0, p2Sum = 0, p3Sum = 0, p4Sum = 0, vd = 0, vn = 0;
  for (;;) {
    uint32_t ta = tick_();
    update();
    uint32_t tu = tick_();
    draw();
    cmdSum += (uint32_t)g_cmds;
    engSum += g_eng; g_eng = 0;
    uint32_t tb = tick_();
    barrier_();
    // Present without blocking: the scanout latches the newest buffer at its own
    // vblank, and with three buffers the next frame is drawn into memory that is
    // neither displayed nor queued (no tearing, no judder from a missed deadline)
    present(g_back);
    // 60 Hz frame pacing on the CLINT. Measured on the board: 1,666,667 ticks
    // span 25.0 ms, i.e. the counter runs at 66.67 MHz (not the 100 MHz the BSP
    // header claims), so one 60 Hz frame is 1,111,111 ticks.
    // The game's timers (spawner interval, cooldowns, regen, the 5 minute stage
    // clock) are frame-based, so the loop must tick at 16.667 ms; the scanout
    // picks up whatever was presented last, so its handshake is deliberately not
    // waited on (that cost a second frame with two buffers). A frame that
    // overruns under a big horde simply continues without waiting.
    next_frame += 1111111u;
    if ((int32_t)(next_frame - tick_()) > 0) {
      while ((int32_t)(next_frame - tick_()) > 0) { }
    } else {
      next_frame = tick_();
    }
    g_front = g_back;
    fbi = (fbi + 1) % NFB;
    g_buf = fbi;
    g_back = fbs[fbi];
    uint32_t tc = tick_();
    tUpdSum += tu - ta; tDrawSum += tb - tu; tPresSum += tc - tb; n++; vframes++;
    vd += vdrop; vn++; vdrop = 0;
    eng5Sum += g_eng5; eng6Sum += g_eng6; eng7Sum += g_eng7;
    n5Sum += g_n5; n6Sum += g_n6; n7Sum += g_n7;
    g_eng5 = g_eng6 = g_eng7 = g_n5 = g_n6 = g_n7 = 0;
    p1Sum += g_p1; p2Sum += g_p2; p3Sum += g_p3; p4Sum += g_p4;
    g_p1 = g_p2 = g_p3 = g_p4 = 0;
    if (!bench_live_done && frame >= 300u) {
      bench_live_done = 1;
      run_bench(1);
      force_full = 1;                   // wipe whatever the benchmark scribbled
      puts_("BENCH2 live: blit_us="); hex_(bench_wall_blit_live);
      puts_(" blit_engc="); hex_(bench_eng_blit_live);
      puts_(" band_us="); hex_(bench_wall_band_live);
      puts_(" band_engc="); hex_(bench_eng_band_live);
      puts_(" fill_us="); hex_(bench_wall_fill_live);
      puts_(" fill_engc="); hex_(bench_eng_fill_live);
      puts_("\r\n");
    }
    M(0) = 0x0dd00008u; M(4) = frame; M(8) = kills; M(12) = (uint32_t)alive_enemies();
    M(16) = (uint32_t)level_n;
    if (n >= 600u) {                    // fixed 600-frame measurement window
      uint32_t du = tDrawSum / n / 67u, cm = cmdSum / n;   // ~66.67 MHz counter
      uint32_t uu = tUpdSum / n / 67u, eu = engSum / n / 67u;
      puts_("SURV vf="); hex_(vframes);
      puts_(" frame="); hex_(frame);
      puts_(" st="); hex_((uint32_t)state);
      puts_(" alive="); hex_((uint32_t)alive_enemies());
      puts_(" drawn="); hex_((uint32_t)g_drawn);
      puts_(" kills="); hex_(kills);
      puts_(" lv="); hex_((uint32_t)level_n);
      puts_(" hp="); hex_((uint32_t)hp);
      puts_(" cmds="); hex_(cm);
      puts_(" upd_us="); hex_(uu);
      puts_(" draw_us="); hex_(du);
      puts_(" eng_us="); hex_(eu);
      puts_(" e5="); hex_(eng5Sum / n / 67u); puts_(" n5="); hex_(n5Sum / n);
      puts_(" e6="); hex_(eng6Sum / n / 67u); puts_(" n6="); hex_(n6Sum / n);
      puts_(" e7="); hex_(eng7Sum / n / 67u); puts_(" n7="); hex_(n7Sum / n);
      puts_(" p1="); hex_(p1Sum / n / 67u); puts_(" p2="); hex_(p2Sum / n / 67u);
      puts_(" p3="); hex_(p3Sum / n / 67u); puts_(" p4="); hex_(p4Sum / n / 67u);
      puts_(" per_cmd_us="); hex_(cm ? du * 10u / cm : 0u);
      puts_(" present_us="); hex_(n ? tPresSum / n / 67u : 0u);
      puts_(" scd="); hex_(spawn_cd); puts_(" sok="); hex_((uint32_t)spawn_ok); puts_(" sfl="); hex_((uint32_t)spawn_fail);
      puts_(" px="); hex_((uint32_t)playerX); puts_(" py="); hex_((uint32_t)playerY);
      puts_(" cam="); hex_((uint32_t)cam_x); puts_(" keyin="); hex_(key_raw());
      puts_(" keymin="); hex_(key_min); puts_(" keymax="); hex_(key_max);
      puts_(" k0min="); hex_(key_min0); puts_(" k0max="); hex_(key_max0);
      key_min = 0xFFFFFFFFu; key_max = 0;
      puts_(" vdrop="); hex_(vd/vn); vd = 0; vn = 0;
      puts_(" vst="); hex_(V(4));          // {locked,pending,enabled}
      puts_(" sf="); hex_(V(0x14));        // scanout frames since reset
      puts_(" UF="); hex_(V(0x18));      // scanout line-buffer underruns: one per pink row
      puts_(" SERR="); hex_(V(0x1c));    // scanout fetch errors
      puts_(" SLN="); hex_(V(0x20));     // scanout lines fetched
      puts_("\r\n");
      if (n >= 600u) {
        tDrawSum = 0; tPresSum = 0; tUpdSum = 0; cmdSum = 0; engSum = 0; n = 0;
        eng5Sum = eng6Sum = eng7Sum = n5Sum = n6Sum = n7Sum = 0;
        p1Sum = p2Sum = p3Sum = p4Sum = 0;
      }
    }
  }
}
