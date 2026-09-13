// Survivors - a Vampire-Survivors style horde game for the Ti60 RISC-V + FPGA board.
//
// Game design imitates Vampire Survivors: automatic weapons (whip / magic wand /
// knife / garlic aura), XP gems that level you up into a choose-1-of-3 upgrade,
// coins, roast health pickups, elite enemies that drop chests, wave swarms, a
// mission timer with a survive-the-stage win, and a title/pause/death flow.
//
// Platform layer is ours. Art: Kenney.nl "Topdown Shooter" (CC0) - the survivor,
// eight humanoid enemies and the grass ground tile - plus procedural pickups.
// Gameplay design reference: timboe/PlaydateSurvivors (MIT).
//
// Rendering model, from measured engine cost (README "Cost model"):
//   one command costs ~(rows x 2.6us) + (bytes / 132MB/s), so a full-screen
//   1.2 MB repaint (18.2 ms measured) is impossible at 60 Hz and even a single
//   sprite blit is dominated by its ROW count, not its pixels. Therefore:
//   a static tiled ground is painted once, each entity restores its own previous
//   rectangle (op=2) and redraws itself (op=3), sprite heights stay 14-20 px, and
//   the HUD is redrawn last every frame so it self-heals. The RISC-V core never
//   writes a pixel; ENEMIES/SPRITES on the HUD and the UART line expose the
//   same-screen element count that the engine sustains at 60 fps.
#include <stdint.h>
#include "soc.h"
#include "ecs_sprites.h"
#include "vs_zh.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT + (o))
#define V(o) REG(IO_APB_SLAVE_0_INPUT + 0x100u + (o))
#define M(o) REG(0xf9000e00u + (o))
#define GPIO_IN REG(SYSTEM_GPIO_0_IO_CTRL)

#define FB0 0x00100000u
#define FB1 0x00230000u
#define STRIDE 2560u
#define W 640
#define H 480
#define BG_BASE 0x00400000u
#define TILE_BASE 0x00600000u       // 512x512 seamless pattern (1 MB)

extern const unsigned char _binary_ecs_atlas_bin_start[];
extern const unsigned char _binary_qb_font_bin_start[];
#define ATLAS ((uint32_t)(uintptr_t)_binary_ecs_atlas_bin_start)
#define FONT  ((uint32_t)(uintptr_t)_binary_qb_font_bin_start)

#define MAX_ENEMY 220
#define ENEMY_CAP 120                // tuned from the on-board 60 fps measurement
#define MAX_SHOT 90
#define MAX_GEM 45
#define MAX_FX 10
#define MAX_PICK 14

// ---- weapons ----
enum { W_NONE, W_WHIP, W_WAND, W_KNIFE, W_GARLIC };
enum { UP_NEW_WHIP = 0, UP_NEW_WAND, UP_NEW_KNIFE, UP_NEW_GARLIC, UP_WLV, UP_MAXHP, UP_SPEED, UP_MAGNET };
typedef struct { uint8_t id, lvl, timer; } weapon_t;
static weapon_t wpn[4];
static int nwpn;

typedef struct {
  int32_t x, y;                  // world coordinates (the map is infinite)
  int16_t vx, vy;
  int16_t ox, oy;                // last painted screen position, per buffer
  uint8_t dw, dh;
  uint8_t hp, type, act, drawn[2];
  uint8_t extra;                 // pierce left, or gem value, or fx life
  uint8_t bnc, prc, spl;         // upgrade stacks: bounce / pierce / split
  int16_t acc;                   // sub-pixel movement accumulator (1/16 px)
} ent_t;

static ent_t enemies[MAX_ENEMY], shots[MAX_SHOT], gems[MAX_GEM], fx[MAX_FX], picks[MAX_PICK], pl;
static ent_t mark, arw;                 // player marker (ring) and chevron

// ---- player / progression ----
static int playerX = W / 2, playerY = H / 2, face = 1;
static int hp_max = 150, regen_t;
static int mpl_cnt = 1, mpl_ang = 30;    // MultiProj{count, spread}
static int bnc_lvl = 0, prc_lvl = 0, spl_lvl = 0, chn_lvl = 0;
static int hp = 100, maxhp = 100, iframes, speed = 5, magnet = 120;
static int level_n = 1, xp, xpNeed = 5, coins, kills, elite_pending;
static uint32_t frame, spawn_cd, swarm_cd, elite_cd;
static int state, sel, dead_t, win_t;             // state: 0 title 1 play 2 levelup 3 dead 4 win
static int in_l, in_r, in_u, in_d, in_dash, autoplay = 1, dash_cd, dash_t, ai_t;
static uint32_t g_back, g_front;
static int g_buf, g_drawn, g_cmds;
static uint32_t vframes;                 // presented frames (menus included)
static uint32_t bench_wall_blit, bench_eng_blit, bench_wall_fill, bench_eng_fill,
                bench_wall_band, bench_eng_band;   // startup cost breakdown
static uint32_t bench_wall_blit_live, bench_eng_blit_live, bench_wall_fill_live,
                bench_eng_fill_live, bench_wall_band_live, bench_eng_band_live;
static int bench_live_done;
static int opts[3];

// ---------------------------------------------------------------- low level
static uint32_t tick_(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }
static int pmod(int v, int m) { int r = v % m; return r < 0 ? r + m : r; }
static void barrier_(void) { __asm__ volatile("fence iorw,iorw" ::: "memory"); }
static void putc_(char c) { while (((REG(SYSTEM_UART_0_IO_CTRL + 4) >> 16) & 255) == 0) {} REG(SYSTEM_UART_0_IO_CTRL) = (uint32_t)c; }
static void puts_(const char* s) { while (*s) putc_(*s++); }
static void hex_(uint32_t v) { for (int n = 28; n >= 0; n -= 4) putc_("0123456789abcdef"[(v >> n) & 15]); }

static int err_n;                       // rejected-command counter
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
static const ecs_sprite_t* spr(int id) { return &ECS_SPRITES[id]; }
static int32_t cam_x, cam_y;             // view top-left in world coordinates
static int title_t, unlocked = 1;        // title countdown; species pool
static int32_t bcx[2], bcy[2];           // camera each buffer was painted with
static int warm, force_full;             // menu warm-up frames / full repaint request

static void restore(int x, int y, int w, int h) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  int b = g_buf;
  int ty = 0;                          // split at the pattern wrap: reading past
  while (ty < h) {                     // the 512/640 border pulls in garbage
    int sy = pmod(bcy[b] + y + ty, 512);
    int sh = 512 - sy; if (sh > h - ty) sh = h - ty;
    int tx = 0;
    while (tx < w) {
      int sx = pmod(bcx[b] + x + tx, 640);
      int sw = 640 - sx; if (sw > w - tx) sw = w - tx;
      cmd_ds(2, TILE_BASE + (uint32_t)sy * 2560u + (uint32_t)sx * 4u,
             g_back + (uint32_t)(y + ty) * STRIDE + (uint32_t)(x + tx) * 4u,
             (uint32_t)sw, (uint32_t)sh, 2560u, STRIDE, 0, 0, 255);
      tx += sw;
    }
    ty += sh;
  }
}
static void fill_rect(int x, int y, int w, int h, uint32_t c) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  cmd(1, 0, g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, (uint32_t)w, (uint32_t)h, 4, c, 0, 255);
}
static void blit(int id, int x, int y) {
  const ecs_sprite_t* s = spr(id);
  if (x < 0 || y < 0 || x + (int)s->w > W || y + (int)s->h > H) return;
  cmd(3, ATLAS + (uint32_t)s->y * ECS_ATLAS_W * 4u,
      g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
      s->w, s->h, ECS_ATLAS_W * 4u, 0, 0, 255);
  g_drawn++;
}
// Hybrid rendering: after a camera move the whole view is repainted and the
// bookkeeping is reset; while the camera stands still each entity only erases
// its own previous rectangle (sampled from the tile pattern at that buffer's
// camera offset), which is far cheaper than repainting 2.4 MB every frame.
// Copy the world-pattern window at world (wx,wy) to the framebuffer at screen
// (sx,sy), splitting at the 640/512 pattern borders: reading linearly past a
// border pulls the next row (wrong pixels) or unmapped DDR (colored garbage) -
// this was the source of the colored-residue trails in dense hordes.
static void pat_blit(int wx, int wy, int sx, int sy, int w, int h) {
  int ty = 0;
  while (ty < h) {
    int sy0 = pmod(wy + ty, 512);
    int sh = 512 - sy0; if (sh > h - ty) sh = h - ty;
    int tx = 0;
    while (tx < w) {
      int sx0 = pmod(wx + tx, 640);
      int sw = 640 - sx0; if (sw > w - tx) sw = w - tx;
      cmd_ds(2, TILE_BASE + (uint32_t)sy0 * 2560u + (uint32_t)sx0 * 4u,
             g_back + (uint32_t)(sy + ty) * STRIDE + (uint32_t)(sx + tx) * 4u,
             (uint32_t)sw, (uint32_t)sh, 2560u, STRIDE, 0, 0, 255);
      tx += sw;
    }
    ty += sh;
  }
}
static void ent_erase(ent_t* e) {
  int b = g_buf;
  if (!e->drawn[b]) return;
  pat_blit(bcx[b] + e->ox, bcy[b] + e->oy, e->ox, e->oy, e->dw, e->dh);
  e->drawn[b] = 0;
}
static void ent_center(int id, ent_t* e) {
  const ecs_sprite_t* s = spr(id);
  int sx = (int)(e->x - cam_x) - s->w / 2, sy = (int)(e->y - cam_y) - s->h / 2;
  ent_erase(e);
  if (sx < 0 || sy < 0 || sx + (int)s->w > W || sy + (int)s->h > H) return;
  e->ox = (int16_t)sx; e->oy = (int16_t)sy;
  e->dw = (uint8_t)s->w; e->dh = (uint8_t)s->h;
  e->drawn[g_buf] = 1;
  blit(id, sx, sy);
}
static void box_center(ent_t* e, int w, int h, uint32_t c) {
  int sx = (int)(e->x - cam_x) - w / 2, sy = (int)(e->y - cam_y) - h / 2;
  ent_erase(e);
  if (sx < 0 || sy < 0 || sx + w > W || sy + h > H) return;
  e->ox = (int16_t)sx; e->oy = (int16_t)sy;
  e->dw = (uint8_t)w; e->dh = (uint8_t)h;
  e->drawn[g_buf] = 1;
  fill_rect(sx, sy, w, h, c);
}
// A flat-coloured puff in world coordinates.
static void box_at(int32_t wx, int32_t wy, int w, int h, uint32_t c) {
  fill_rect((int)(wx - cam_x) - w / 2, (int)(wy - cam_y) - h / 2, w, h, c);
}

// ---- infinite map: a 512x512 periodic pattern, windowed per frame ----
// Boot tiles one seamless 64x64 grass cell (cropped from the flashed field at
// 0,0) into a 512x512 pattern in DDR. Each frame the camera view is then just
// up to four modular window copies: the map never ends and nothing large is
// ever stored or regenerated.
static void build_pattern(void) {
  // 640x512 pattern = the seamless 64px grass tile tiled 10x8; the row pitch
  // matches the framebuffer, so any window copy up to 640 px wide is one legal
  // command (a 2048-pitch pattern broke every restore wider than 128 px)
  for (int ty = 0; ty < 8; ty++)
    for (int tx = 0; tx < 10; tx++)
      cmd_ds(2, BG_BASE, TILE_BASE + (uint32_t)ty * 163840u + (uint32_t)tx * 256u,
             64, 64, 2560u, 2560u, 0, 0, 255);
}
static void paint_view(void) {
  int px = pmod(cam_x, 640), py = pmod(cam_y, 512);
  int ty = 0;
  while (ty < H) {
    int sy = (py + ty) % 512;
    int sh = 512 - sy; if (sh > H - ty) sh = H - ty;
    int tx = 0;
    while (tx < W) {
      int sx = (px + tx) % 640;
      int sw = 640 - sx; if (sw > W - tx) sw = W - tx;
      cmd_ds(2, TILE_BASE + (uint32_t)sy * 2560u + (uint32_t)sx * 4u,
             g_back + (uint32_t)ty * STRIDE + (uint32_t)tx * 4u,
             (uint32_t)sw, (uint32_t)sh, 2560u, STRIDE, 0, 0, 255);
      tx += sw;
    }
    ty += sh;
  }
}

static void hud_text(int x, int y, const char* t) {
  int n = 0;
  for (const char* p = t; *p; p++) n++;
  if (n == 0) return;                 // a zero-width command is rejected by the engine
  restore(x, y, n * 8, 8);
  for (; *t; t++, x += 8) {
    int c = (unsigned char)*t;
    if (c < 32 || c > 126) continue;
    cmd(3, FONT + (uint32_t)(c - 32) * 256u, g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
        8, 8, 32u, 0, 0, 255);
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
  restore(x, y, w, h);
  fill_rect(x, y, w, h, bg);
  int fw = w * pct / 100;
  if (fw > 0) fill_rect(x, y, fw, h, fg);
}
// Chinese label text: 12x12 glyphs that live in the same atlas as the sprites, so
// each one is an ordinary colour-key blit. Numbers stay in the 8x8 ASCII font.
static void zh_text(int x, int y, const zh_str_t* s) {
  int w = s->n * ZH_W;
  if (x < 0 || y < 0 || x + w > W || y + ZH_W > H) return;
  restore(x, y, w, ZH_W);
  for (int i = 0; i < s->n; i++, x += ZH_W) {
    cmd(3, ATLAS + (uint32_t)ZH_Y[s->idx[i]] * ECS_ATLAS_W * 4u,
        g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
        ZH_W, ZH_W, ECS_ATLAS_W * 4u, 0, 0, 255);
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
static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}
// enemy sprite for each spawn class: eight humanoid types, index 1..8
static int enemy_sprite(int cls) {
  static const uint8_t s[9] = { ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST,ECS_GHOST };
  return s[cls < 0 ? 0 : (cls > 8 ? 8 : cls)];
}
static void elite_at(int x, int y) {
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    enemies[i].act = 1; enemies[i].type = ECS_GHOST; enemies[i].hp = 40; enemies[i].extra = 1;
    enemies[i].x = x; enemies[i].y = y; enemies[i].vx = enemies[i].vy = 0;
    return;
  }
}
static void spawn_at(int32_t x, int32_t y) {
  if (alive_enemies() >= ENEMY_CAP) return;
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    enemies[i].act = 1; enemies[i].type = ECS_GHOST;
    enemies[i].hp = 10; enemies[i].extra = 0;    // upstream enemy prefab: hp10 dmg1 exp2
    enemies[i].x = x; enemies[i].y = y;
    enemies[i].acc = 0;
    return;
  }
}
static void spawn_enemy(void) {
  if (alive_enemies() >= ENEMY_CAP) return;
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    int side = rnd() % 4;
    int32_t x, y;
    if (side == 0)      { x = cam_x - 30;     y = cam_y + rnd() % H; }
    else if (side == 1) { x = cam_x + W + 30; y = cam_y + rnd() % H; }
    else if (side == 2) { x = cam_x + rnd() % W; y = cam_y - 30; }
    else                { x = cam_x + rnd() % W; y = cam_y + H + 30; }
    spawn_at(x, y);
    return;
  }
}
static void add_fx(int id, int x, int y, int life) {
  for (int i = 0; i < MAX_FX; i++) if (!fx[i].act) {
    fx[i].act = 1; fx[i].type = (uint8_t)id; fx[i].x = x; fx[i].y = y;
    fx[i].extra = (uint8_t)life; return;
  }
}
static void drop_loot(int x, int y, int val, int coin) {
  // XP gem: value grows with enemy type; every gem is one cheap 8-row blit
  for (int i = 0; i < MAX_GEM; i++) if (!gems[i].act) {
    gems[i].act = 1; gems[i].x = x; gems[i].y = y;
    gems[i].vx = gems[i].vy = 0; gems[i].type = 0;
    gems[i].extra = (uint8_t)val;
    gems[i].hp = (uint8_t)coin;               // red gems also drop a coin
    return;
  }
  // pool full: merge into the nearest gem instead of dropping another one, the
  // same trick the reference game uses to keep the pickup count bounded
  int best = -1, bd = 1 << 30;
  for (int i = 0; i < MAX_GEM; i++) {
    int dx = gems[i].x - x, dy = gems[i].y - y;
    int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (d < bd) { bd = d; best = i; }
  }
  if (best >= 0 && gems[best].extra < 240) {
    gems[best].extra = (uint8_t)(gems[best].extra + val);
    if (coin) gems[best].hp = 1;
  }
}
static void kill_enemy(int j) {
  kills++;
  if (enemies[j].extra) elite_pending++;      // elite -> chest
  else {
    // later spawn classes are worth more XP and the strongest drop coins
    int t = enemies[j].type;
    int val = (t >= ECS_GHOST) ? 5 : (t >= ECS_MAN) ? 3 : 1;
    drop_loot(enemies[j].x, enemies[j].y, val, t >= ECS_GHOST);
  }
  enemies[j].act = 0;
}
static int pick_option(void) {
  // candidate upgrades: new weapons while a slot is free, else weapon levels and passives
  int cand[12], n = 0;
  if (nwpn < 4) {
    for (int w = W_WHIP; w <= W_GARLIC; w++) {
      int owned = 0;
      for (int i = 0; i < nwpn; i++) if (wpn[i].id == w) owned = 1;
      if (!owned) cand[n++] = UP_NEW_WHIP + (w - W_WHIP);
    }
  }
  if (nwpn > 0) for (int i = 0; i < nwpn; i++) if (wpn[i].lvl < 8) cand[n++] = UP_WLV;
  cand[n++] = UP_MAXHP; cand[n++] = UP_SPEED; cand[n++] = UP_MAGNET;
  for (int k = 0; k < 3; k++) opts[k] = cand[rnd() % n];
  return n;
}
static void apply_option(int o) {
  if (o <= UP_NEW_GARLIC) {
    wpn[nwpn].id = (uint8_t)(W_WHIP + o); wpn[nwpn].lvl = 1; wpn[nwpn].timer = 0; nwpn++;
  } else if (o == UP_WLV) {
    int i = rnd() % nwpn; if (wpn[i].lvl < 8) wpn[i].lvl++;
  } else if (o == UP_MAXHP) {
    maxhp += 20; hp += 20; if (hp > maxhp) hp = maxhp;
  } else if (o == UP_SPEED) {
    speed++;
  } else if (o == UP_MAGNET) {
    magnet += 60;
  }
}
// The single weapon: the dagger. Fires at the nearest enemy every second;
// upgrades add behaviors exactly like the upstream add_*_system components.
static void fire_dagger(void) {
  int best = -1, bd = 1 << 30;
  for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
    int dx = enemies[j].x - playerX, dy = enemies[j].y - playerY;
    int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (d < bd) { bd = d; best = j; }
  }
  if (best < 0) return;
  int dx = enemies[best].x - playerX, dy = enemies[best].y - playerY;
  int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
  int st = ax > ay ? ax : ay; if (st == 0) st = 1;
  int bvx = dx * 40 / st, bvy = dy * 40 / st;          // 150 px/s in 1/16 px/frame
  int cnt = mpl_cnt;
  for (int k = 0; k < cnt; k++) {
    int vx = bvx, vy = bvy;
    for (int r = 0; r < k; r++) {                      // spread: rotate 30 deg per index
      int nvx = (vx * 13 - vy * 8) / 15, nvy = (vx * 8 + vy * 13) / 15;
      vx = nvx; vy = nvy;
    }
    for (int i = 0; i < MAX_SHOT; i++) if (!shots[i].act) {
      shots[i].act = 1; shots[i].type = ECS_DAGGER;
      shots[i].extra = 900;                            // lifetime: 15 s at 60 fps
      shots[i].hp = 2;                                 // upstream Damage{2}
      shots[i].x = playerX; shots[i].y = playerY;
      shots[i].vx = (int16_t)vx; shots[i].vy = (int16_t)vy;
      shots[i].bnc = (uint8_t)bnc_lvl; shots[i].prc = (uint8_t)prc_lvl;
      shots[i].spl = (uint8_t)spl_lvl; shots[i].acc = 0;
      break;
    }
  }
}
// hit handling shared by the projectile collision paths
static void shot_hit(int i, int j) {
  enemies[j].hp = (uint8_t)(enemies[j].hp > shots[i].hp ? enemies[j].hp - shots[i].hp : 0);
  if (!enemies[j].hp) { kill_enemy(j); }
  if (shots[i].bnc) {                       // bounce: retarget the nearest other ghost
    int best = -1, bd = 1 << 30;
    for (int k = 0; k < MAX_ENEMY; k++) if (enemies[k].act && k != j) {
      int dx = enemies[k].x - shots[i].x, dy = enemies[k].y - shots[i].y;
      int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
      if (d < bd) { bd = d; best = k; }
    }
    if (best >= 0) {
      int dx = enemies[best].x - shots[i].x, dy = enemies[best].y - shots[i].y;
      int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
      int st = ax > ay ? ax : ay; if (st == 0) st = 1;
      shots[i].vx = (int16_t)(dx * 40 / st); shots[i].vy = (int16_t)(dy * 40 / st);
      shots[i].bnc--;
      return;
    }
  }
  shots[i].act = 0;
}
static void reset_game(void) {
  for (int i = 0; i < MAX_ENEMY; i++) enemies[i].act = 0;
  for (int i = 0; i < MAX_SHOT; i++) shots[i].act = 0;
  for (int i = 0; i < MAX_GEM; i++) gems[i].act = 0;
  for (int i = 0; i < MAX_FX; i++) fx[i].act = 0;
  for (int i = 0; i < MAX_PICK; i++) picks[i].act = 0;
  wpn[0].id = W_WHIP; wpn[0].lvl = 1; wpn[0].timer = 0; nwpn = 1;
  playerX = 0; playerY = 0; face = 1;
  cam_x = -W / 2; cam_y = -H / 2; title_t = 0; unlocked = 1;
  force_full = 1; warm = 2;
  hp = 100; maxhp = 100; speed = 5; magnet = 120;
  level_n = 1; xp = 0; xpNeed = 5; coins = 0; kills = 0; iframes = 90;
  frame = 0; spawn_cd = 30; swarm_cd = 900; elite_cd = 2400; elite_pending = 0;
  dash_cd = 0; dash_t = 0;
  sel = 0; dead_t = 0; win_t = 0;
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
static void level_up(void) {
  xp = 0;
  xpNeed += 3 + level_n;
  level_n++;
  hp += 8; if (hp > maxhp) hp = maxhp;
  state = 2;
  sel = 0;
  warm = 2; force_full = 1;            // freeze the world onto both buffers
  pick_option();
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
  int ngem = 1 << 30, gemx = 0, gemy = 0;
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    int dx = playerX - enemies[i].x, dy = playerY - enemies[i].y;
    int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (d < nearest) nearest = d;
    if (d < 150) { bx += (dx > 0) - (dx < 0); by += (dy > 0) - (dy < 0); }
  }
  for (int i = 0; i < MAX_GEM; i++) if (gems[i].act) {
    int dx = playerX - gems[i].x, dy = playerY - gems[i].y;
    int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
    if (d < ngem) { ngem = d; gemx = gems[i].x; gemy = gems[i].y; }
  }
  in_l = in_r = in_u = in_d = in_dash = 0;
  if (nearest < 70) {                       // kite away from the horde
    if (bx > 0) in_l = 1; else if (bx < 0) in_r = 1;
    if (by > 0) in_u = 1; else if (by < 0) in_d = 1;
    if (nearest < 40) in_dash = 1;
  } else if (ngem < (1 << 30)) {            // otherwise vacuum up XP
    if (gemx < playerX - 6) in_l = 1; else if (gemx > playerX + 6) in_r = 1;
    if (gemy < playerY - 6) in_u = 1; else if (gemy > playerY + 6) in_d = 1;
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

static void read_input(void) {
  uint32_t raw = (~GPIO_IN) & 0xFu;   // KEY1=up KEY2=left KEY3=down KEY4=right
  in_u = (int)(raw & 1u);
  in_l = (int)((raw >> 1) & 1u);
  in_d = (int)((raw >> 2) & 1u);
  in_r = (int)((raw >> 3) & 1u);
  in_dash = 0;
  int c;
  while ((c = uart_get()) >= 0) {
    if (c == 'P' || c == 'p') { screenshot(); continue; }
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
static void update(void) {
  read_input();
  if (state == 0) {                    // animated title; 5 s idle hands over to the AI
    title_t++;
    if (in_l || in_r || in_u || in_d || in_dash) { autoplay = 0; reset_game(); state = 1; return; }
    if (title_t > 300) { autoplay = 1; reset_game(); state = 1; return; }
    return;
  }
  if (state == 2) {                    // level-up: hard pause while choosing
    if (in_l) { sel = (sel + 2) % 3; }
    if (in_r) { sel = (sel + 1) % 3; }
    if (in_u || in_d || in_dash) { apply_option(opts[sel]); state = 1; iframes = 20; force_full = 1; }
    return;
  }
  if (state == 3) {                    // dead
    if (++dead_t > 240 || in_u || in_d || in_l || in_r || in_dash) enter_title();
    return;
  }
  if (state == 4) {                    // survived the stage
    if (++win_t > 600 || in_u || in_d || in_l || in_r || in_dash) enter_title();
    return;
  }
  frame++;
  int mv = speed;
  if ((in_l || in_r) && (in_u || in_d)) mv = speed * 3 / 4;
  if (in_l) { playerX -= mv; face = -1; }
  if (in_r) { playerX += mv; face = 1; }
  if (in_u) playerY -= mv;
  if (in_d) playerY += mv;
  if (iframes) iframes--;
  cam_x = (int32_t)playerX - W / 2;    // the player stays centred, the map scrolls
  cam_y = (int32_t)playerY - H / 2;

  if (frame >= 18000u && state == 1) { state = 4; win_t = 0; return; }   // 5 minutes

  // spawn pressure ramps well past the kill rate so the horde saturates at
  // ENEMY_CAP - that ceiling is the number this demo exists to measure
  // upstream spawner: one enemy per spawn tick just outside the view (+200 px
  // margin, ours +140 at 2/3 scale); the interval shrinks as the level grows:
  // interval = max(0.0167s, BASE - 2*level/100) with BASE = 1 s
  if (--spawn_cd == 0) {
    spawn_enemy();
    int iv = 60 - (120 * (int)level_n) / 100;
    spawn_cd = iv < 1 ? 1 : iv;
  }
  if (--swarm_cd == 0) {                         // ring rush, just off-screen
    for (int i = 0; i < 6; i++) {
      int32_t o = (int32_t)(i - 2) * (W / 5);
      int cls = 1 + rnd() % unlocked;
      spawn_at(cam_x + o, cam_y - 40); spawn_at(cam_x + o, cam_y + H + 40);
      spawn_at(cam_x - 40, cam_y + H / 2 + o, cls); spawn_at(cam_x + W + 40, cam_y + H / 2 + o, cls);
    }
    swarm_cd = 3600;
  }
  if (--elite_cd == 0) { elite_at(playerX - 60, cam_y - 30); elite_cd = 5400; }

  // enemies: walk at the player, touch damage, knock back on contact
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    const ecs_sprite_t* s = spr(enemies[i].type);
    if (enemies[i].x < cam_x - 300 || enemies[i].x > cam_x + W + 300 ||
        enemies[i].y < cam_y - 300 || enemies[i].y > cam_y + H + 300) {
      enemies[i].act = 0;            // fell too far behind: recycle, as the official game does
      continue;
    }
    // upstream follow_target_system: velocity = normalize(target-pos)*speed(25),
    // with StoppingDistance 16 (ours 11 at 2/3 scale) - ghosts ring the player
    int32_t dx = playerX - enemies[i].x, dy = playerY - enemies[i].y;
    int32_t adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    if (dist > 11) {
      enemies[i].acc += 25;          // 25 px/s upstream
      int step = enemies[i].acc / 60;
      enemies[i].acc -= (uint16_t)(step * 60);
      if (step > adx) step = adx; if (step > ady && ady < step) step = ady;
      enemies[i].x += (dx > 0 ? step : (dx < 0 ? -step : 0));
      enemies[i].y += (dy > 0 ? step : (dy < 0 ? -step : 0));
    }
    if (overlap(playerX - 8, playerY - 6, 16, 12,
                enemies[i].x - (int)s->w / 2, enemies[i].y - (int)s->h / 2, s->w, s->h)) {
      player_hit(1);
      enemies[i].y += 10;
    }
  }

  // weapons
  for (int i = 0; i < nwpn; i++) {
    int period = wpn[i].id == W_WAND ? 34 - wpn[i].lvl * 2
               : wpn[i].id == W_KNIFE ? 22 - wpn[i].lvl
               : wpn[i].id == W_GARLIC ? 60 - wpn[i].lvl * 3
               : 30 - wpn[i].lvl * 2;                    // whip
    if (period < 8) period = 8;
    if (++wpn[i].timer >= period) { wpn[i].timer = 0; weapon_fire(&wpn[i]); }
  }

  // shots
  for (int i = 0; i < MAX_SHOT; i++) if (shots[i].act) {
    shots[i].x += shots[i].vx; shots[i].y += shots[i].vy;
    if (shots[i].x < -20 || shots[i].x > W + 20 || shots[i].y < 20 || shots[i].y > H + 20) {
      shots[i].act = 0; continue;
    }
    for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
      const ecs_sprite_t* s = spr(enemies[j].type);
      if (overlap(shots[i].x - 3, shots[i].y - 4, 6, 8,
                  enemies[j].x - (int)s->w / 2, enemies[j].y - (int)s->h / 2, s->w, s->h)) {
        int dmg = shots[i].hp;
        enemies[j].hp = (uint8_t)(enemies[j].hp > dmg ? enemies[j].hp - dmg : 0);
        if (!enemies[j].hp) kill_enemy(j);
        if (--shots[i].extra == 0) { shots[i].act = 0; break; }
      }
    }
  }

  // gems and pickups: drift to the player when close, collect on touch
  for (int i = 0; i < MAX_GEM; i++) if (gems[i].act) {
    int dx = playerX - gems[i].x, dy = playerY - gems[i].y;
    if (dx > -magnet && dx < magnet && dy > -magnet && dy < magnet) {
      gems[i].x += (dx > 0 ? 3 : (dx < 0 ? -3 : 0));
      gems[i].y += (dy > 0 ? 3 : (dy < 0 ? -3 : 0));
    }
    if (overlap(playerX - 10, playerY - 8, 20, 16, gems[i].x - 4, gems[i].y - 4, 8, 8)) {
      xp += gems[i].extra;
      if (gems[i].hp) {
        for (int p = 0; p < MAX_PICK; p++) if (!picks[p].act) {
          picks[p].act = 1; picks[p].x = gems[i].x; picks[p].y = gems[i].y;
          picks[p].type = VS_COIN; picks[p].vx = picks[p].vy = 0; picks[p].extra = 0; break;
        }
      }
      gems[i].act = 0;
      while (xp >= xpNeed && state == 1) level_up();
    }
  }
  for (int i = 0; i < MAX_PICK; i++) if (picks[i].act) {
    int dx = playerX - picks[i].x, dy = playerY - picks[i].y;
    if (dx > -magnet && dx < magnet && dy > -magnet && dy < magnet) {
      picks[i].x += (dx > 0 ? 3 : (dx < 0 ? -3 : 0));
      picks[i].y += (dy > 0 ? 3 : (dy < 0 ? -3 : 0));
    }
    if (overlap(playerX - 10, playerY - 8, 20, 16, picks[i].x - 5, picks[i].y - 5, 10, 10)) {
      if (picks[i].type == VS_COIN) coins++;
      else if (picks[i].type == VS_ROAST) { hp += 30; if (hp > maxhp) hp = maxhp; }
      else if (picks[i].type == VS_CHEST) {              // chest: a free level-up
        xp = xpNeed - 1;
        for (int g = 0; g < 6; g++) {
          for (int q = 0; q < MAX_GEM; q++) if (!gems[q].act) {
            gems[q].act = 1; gems[q].x = (playerX + rnd() % 60 - 30);
            gems[q].y = (playerY + rnd() % 60 - 30); gems[q].extra = 5;
            gems[q].hp = 0; break;
          }
        }
      }
      picks[i].act = 0;
    }
  }
  // elites drop a chest when they die (elite_pending), and a rare roast spawns over time
  if (elite_pending) {
    for (int p = 0; p < MAX_PICK; p++) if (!picks[p].act) {
      picks[p].act = 1; picks[p].x = playerX; picks[p].y = (playerY + 40);
      picks[p].type = VS_CHEST; picks[p].vx = picks[p].vy = 0; picks[p].extra = 0; break;
    }
    elite_pending = 0;
  }
  if ((frame % 900u) == 0u) {
    for (int p = 0; p < MAX_PICK; p++) if (!picks[p].act) {
      picks[p].act = 1; picks[p].x = (40 + rnd() % (W - 80)); picks[p].y = (60 + rnd() % (H - 120));
      picks[p].type = VS_ROAST; picks[p].vx = picks[p].vy = 0; picks[p].extra = 0; break;
    }
  }

  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) if (--fx[i].extra == 0) fx[i].act = 0;
}

// ---------------------------------------------------------------- draw
static const zh_str_t* opt_zh(int o) {
  switch (o) {
    case UP_NEW_WHIP:  return &ZH_NEWW_WHIP;
    case UP_NEW_WAND:  return &ZH_NEWW_WAND;
    case UP_NEW_KNIFE: return &ZH_NEWW_KNIFE;
    case UP_NEW_GARLIC:return &ZH_NEWW_GARLIC;
    case UP_WLV:       return &ZH_WLV;
    case UP_MAXHP:     return &ZH_MAXHP;
    case UP_SPEED:     return &ZH_SPEED;
    default:           return &ZH_MAGNET;
  }
}
static void draw_hud(void) {
  // XP bar across the top, exactly like the reference game
  int pct = xpNeed ? xp * 100 / xpNeed : 0;
  if (pct > 100) pct = 100;
  hud_bar(0, 0, W, 6, pct, 0xff202830u, 0xff58c8ffu);
  zh_text(6, 8, &ZH_LV); hud_num(6 + 2 * ZH_W + 4, 10, (uint32_t)level_n, 3);
  uint32_t t = frame / 60u;
  hud_num(W / 2 - 20, 10, t / 60u, 2); hud_text(W / 2 - 4, 10, ":"); hud_num(W / 2 + 4, 10, t % 60u, 2);
  zh_text(W - 152, 8, &ZH_KILL); hud_num(W - 104, 10, kills, 5);
  zh_text(W - 64, 8, &ZH_GOLD); hud_num(W - 16, 10, coins, 4);

  // health bar floats over the player, as in the reference game; skipped when it
  // would land in the top HUD band (the bar would keep clipping the bars/labels)
  int hw = 34, hx = playerX - cam_x - hw / 2, hy = playerY - cam_y - 24;   // screen coords
  if (hy > 26) hud_bar(hx, hy, hw, 4, hp * 100 / maxhp, 0xff501818u, 0xff54e070u);
  zh_text(6, H - 16, &ZH_ENEM); hud_num(6 + 2 * ZH_W + 4, H - 14, (uint32_t)alive_enemies(), 4);
  zh_text(120, H - 16, &ZH_SPR); hud_num(120 + 2 * ZH_W + 4, H - 14, (uint32_t)g_drawn, 4);
}
static void draw(void) {
  g_drawn = 0; g_cmds = 0;
  int b = g_buf;
  int menu = (state != 1);
  int full = menu ? (warm > 0) : (bcx[b] != cam_x || bcy[b] != cam_y || force_full);
  if (menu && full) warm--;
  if (full) {
    paint_view();
    for (int i = 0; i < MAX_ENEMY; i++) enemies[i].drawn[b] = 0;
    for (int i = 0; i < MAX_SHOT; i++) shots[i].drawn[b] = 0;
    for (int i = 0; i < MAX_GEM; i++) gems[i].drawn[b] = 0;
    for (int i = 0; i < MAX_FX; i++) fx[i].drawn[b] = 0;
    for (int i = 0; i < MAX_PICK; i++) picks[i].drawn[b] = 0;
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
    for (int i = 0; i < MAX_GEM; i++) ent_erase(&gems[i]);
    for (int i = 0; i < MAX_FX; i++) ent_erase(&fx[i]);
    for (int i = 0; i < MAX_PICK; i++) ent_erase(&picks[i]);
    ent_erase(&pl); ent_erase(&mark); ent_erase(&arw);
  }
  for (int i = 0; i < MAX_GEM; i++) if (gems[i].act && ents) ent_center(ECS_GEM, &gems[i]);
  for (int i = 0; i < MAX_PICK; i++) if (picks[i].act) ent_center(picks[i].type, &picks[i]);
  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) ent_center(fx[i].type, &fx[i]);
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) ent_center(enemies[i].type, &enemies[i]);
  for (int i = 0; i < MAX_SHOT; i++) if (shots[i].act) ent_center(shots[i].type, &shots[i]);

  // Which figure is the player's? Mark it: a bright ring at the feet plus a
  // chevron over the head, drawn before the sprite so it reads as "standing on it".
  if (ents && state != 3 && state != 4) {
    mark.x = playerX; mark.y = playerY + 6;
    ent_center(VS_MARK, &mark);
    arw.x = playerX; arw.y = playerY - 28;
    ent_center(VS_ARROW, &arw);
  }
  if (ents && state != 3 && state != 4 && (iframes == 0 || (frame & 4))) ent_center(ECS_PLAYER, &pl);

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
    for (int i = 0; i < 3; i++) {
      int x = 40 + i * 200, y = 190, w = 180, h = 76;
      restore(x, y, w, h);
      fill_rect(x, y, w, h, i == sel ? 0xff2b4a6a : 0xff202028);
      fill_rect(x, y, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      fill_rect(x, y + h - 2, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      const zh_str_t* nm = opt_zh(opts[i]);
      zh_text(x + (w - (int)nm->n * ZH_W) / 2, y + 18, nm);
      if (i == sel) hud_text(x + (w - 80) / 2, y + 48, "KEY1 = OK");
    }
  } else if (state == 3) {
    zh_center(H / 2 - 40, &ZH_DIED);
    zh_center(H / 2 + 4, &ZH_RETRY);
  } else if (state == 4) {
    zh_center(H / 2 - 40, &ZH_SURVIVED);
    zh_text(W / 2 - 100, H / 2 + 2, &ZH_KILL);
    hud_num(W / 2 - 52, H / 2 + 4, kills, 5);
  }
}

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
  uint32_t wall = (b1 - b0) / 200u / 100u, eng = B(0x2c);
  if (live) { bench_wall_blit_live = wall; bench_eng_blit_live = eng; }
  else      { bench_wall_blit = wall; bench_eng_blit = eng; }
  b0 = tick_();
  for (int i = 0; i < 50; i++)
    cmd(2, BG_BASE + 100u * W * 4u + 64u, g_back + 100u * STRIDE + 64u,
        (uint32_t)W, 16, (uint32_t)W * 4u, 0, 0, 255);
  b1 = tick_();
  wall = (b1 - b0) / 50u / 100u; eng = B(0x2c);
  if (live) { bench_wall_band_live = wall; bench_eng_band_live = eng; }
  else      { bench_wall_band = wall; bench_eng_band = eng; }
  b0 = tick_();
  for (int i = 0; i < 200; i++)
    cmd(1, 0, g_back + 100u * STRIDE + 64u, 1, 1, 4, 0xff00ff00u, 0, 255);
  b1 = tick_();
  wall = (b1 - b0) / 200u / 100u; eng = B(0x2c);
  if (live) { bench_wall_fill_live = wall; bench_eng_fill_live = eng; }
  else      { bench_wall_fill = wall; bench_eng_fill = eng; }
}

void main(void) {
  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107; REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;
  puts_("ECS SURVIVORS - faithful port of ptidejteam/ecs-survivors (GPL-3.0)");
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

  g_front = FB0; g_back = FB1; g_buf = 1;
  build_pattern();
  {
    uint32_t sum = 0;
    const volatile uint32_t* q = (const volatile uint32_t*)(uintptr_t)TILE_BASE;
    for (uint32_t i = 0; i < 16384u; i++) sum += q[i];   // first 64 KiB of the pattern
    puts_("PATCHK="); hex_(sum); puts_("\r\n");
  }
  paint_view();
  g_back = FB1;
  paint_view();
  g_back = FB1;
  V(8) = g_front; barrier_(); V(12) = 1;
  enter_title();

  uint32_t tDrawSum = 0, tPresSum = 0, cmdSum = 0, n = 0;
  for (;;) {
    uint32_t ta = tick_();
    update();
    draw();
    cmdSum += (uint32_t)g_cmds;
    uint32_t tb = tick_();
    barrier_();
    V(8) = g_back; barrier_(); V(12) = 1;
    uint32_t t = tick_();
    while (V(4) & 2) if ((uint32_t)(tick_() - t) > 100000000u) { puts_("PRESENT TIMEOUT\r\n"); for (;;) {} }
    uint32_t tc = tick_();
    tDrawSum += tb - ta; tPresSum += tc - tb; n++; vframes++;
    uint32_t tmp = g_front; g_front = g_back; g_back = tmp;
    g_buf ^= 1;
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
      uint32_t du = tDrawSum / n / 100u, cm = cmdSum / n;
      puts_("BENCH blit_us="); hex_(bench_wall_blit);
      puts_(" blit_eng_cyc="); hex_(bench_eng_blit);
      puts_(" fill_us="); hex_(bench_wall_fill);
      puts_(" fill_eng_cyc="); hex_(bench_eng_fill);
      puts_(" band_us="); hex_(bench_wall_band);
      puts_(" band_eng_cyc="); hex_(bench_eng_band);
      puts_("\r\n");
      puts_("SURV vf="); hex_(vframes);
      puts_(" frame="); hex_(frame);
      puts_(" st="); hex_((uint32_t)state);
      puts_(" alive="); hex_((uint32_t)alive_enemies());
      puts_(" drawn="); hex_((uint32_t)g_drawn);
      puts_(" kills="); hex_(kills);
      puts_(" coins="); hex_(coins);
      puts_(" lv="); hex_((uint32_t)level_n);
      puts_(" hp="); hex_((uint32_t)hp);
      puts_(" w="); hex_((uint32_t)nwpn);
      puts_(" cmds="); hex_(cm);
      puts_(" draw_us="); hex_(du);
      puts_(" per_cmd_us="); hex_(cm ? du * 10u / cm : 0u);
      puts_(" present_us="); hex_(n ? tPresSum / n / 100u : 0u);
      puts_(" UF="); hex_(V(0x18));      // scanout line-buffer underruns: one per pink row
      puts_(" SERR="); hex_(V(0x1c));    // scanout fetch errors
      puts_(" SLN="); hex_(V(0x20));     // scanout lines fetched
      puts_(" BENCH blit_us="); hex_(bench_wall_blit);
      puts_(" blit_eng="); hex_(bench_eng_blit);
      puts_(" fill_us="); hex_(bench_wall_fill);
      puts_(" fill_eng="); hex_(bench_eng_fill);
      puts_(" band_us="); hex_(bench_wall_band);
      puts_(" band_eng="); hex_(bench_eng_band);
      puts_("\r\n");
      if (bench_live_done) {
        puts_("BENCH2 live blit_us="); hex_(bench_wall_blit_live);
        puts_(" blit_eng="); hex_(bench_eng_blit_live);
        puts_(" fill_us="); hex_(bench_wall_fill_live);
        puts_(" fill_eng="); hex_(bench_eng_fill_live);
        puts_(" band_us="); hex_(bench_wall_band_live);
        puts_(" band_eng="); hex_(bench_eng_band_live);
        puts_("\r\n");
      }
      tDrawSum = 0; tPresSum = 0; cmdSum = 0; n = 0;
    }
  }
}
