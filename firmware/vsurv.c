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
#include "vs_sprites.h"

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

extern const unsigned char _binary_vs_atlas_bin_start[];
extern const unsigned char _binary_qb_font_bin_start[];
#define ATLAS ((uint32_t)(uintptr_t)_binary_vs_atlas_bin_start)
#define FONT  ((uint32_t)(uintptr_t)_binary_qb_font_bin_start)

#define MAX_ENEMY 300
#define ENEMY_CAP 70                 // tuned from the on-board 60 fps measurement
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
  int16_t x, y, vx, vy;
  int16_t ox[2], oy[2];
  uint8_t dw[2], dh[2];
  uint8_t hp, type, act, drawn[2];
  uint8_t extra;                 // pierce left, or gem value, or fx life
} ent_t;

static ent_t enemies[MAX_ENEMY], shots[MAX_SHOT], gems[MAX_GEM], fx[MAX_FX], picks[MAX_PICK], pl;

// ---- player / progression ----
static int playerX = W / 2, playerY = H / 2, face = 1;
static int hp = 100, maxhp = 100, iframes, speed = 5, magnet = 120;
static int level_n = 1, xp, xpNeed = 5, coins, kills, elite_pending;
static uint32_t frame, spawn_cd, swarm_cd, elite_cd;
static int state, sel, dead_t, win_t;             // state: 0 title 1 play 2 levelup 3 dead 4 win
static int in_l, in_r, in_u, in_d, in_dash, autoplay = 1, dash_cd, dash_t, ai_t;
static uint32_t g_back, g_front;
static int g_buf, g_drawn, g_cmds;
static uint32_t vframes;                 // presented frames (menus included)
static int opts[3];

// ---------------------------------------------------------------- low level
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
  g_cmds++;
  uint32_t t = tick_();
  while (!(B(4) & 2)) if ((uint32_t)(tick_() - t) > 200000000u) { puts_("CMD TIMEOUT\r\n"); for (;;) {} }
  if (B(4) & 4) {
    puts_("CMD ERR code="); hex_(B(0x34)); puts_(" op="); hex_(op);
    puts_(" src="); hex_(src); puts_(" dst="); hex_(dst);
    puts_(" w="); hex_(w); puts_(" h="); hex_(h); puts_("\r\n");
    for (;;) {}
  }
}
static const vs_sprite_t* spr(int id) { return &VS_SPRITES[id]; }

static void restore(int x, int y, int w, int h) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  cmd(2, BG_BASE + (uint32_t)y * W * 4u + (uint32_t)x * 4u,
      g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
      (uint32_t)w, (uint32_t)h, (uint32_t)W * 4u, 0, 0, 255);
}
static void fill_rect(int x, int y, int w, int h, uint32_t c) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  cmd(1, 0, g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, (uint32_t)w, (uint32_t)h, 4, c, 0, 255);
}
static void blit(int id, int x, int y) {
  const vs_sprite_t* s = spr(id);
  if (x < 0 || y < 0 || x + (int)s->w > W || y + (int)s->h > H) return;
  cmd(3, ATLAS + (uint32_t)s->y * VS_ATLAS_W * 4u,
      g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
      s->w, s->h, VS_ATLAS_W * 4u, 0, 0, 255);
  g_drawn++;
}
static void ent_erase(ent_t* e) {
  int b = g_buf;
  if (!e->drawn[b]) return;
  restore(e->ox[b], e->oy[b], e->dw[b], e->dh[b]);
  e->drawn[b] = 0;
}
static void ent_draw(int id, ent_t* e, int x, int y) {
  const vs_sprite_t* s = spr(id);
  int b = g_buf;
  ent_erase(e);
  if (x < 0 || y < 0 || x + (int)s->w > W || y + (int)s->h > H) return;
  e->ox[b] = (int16_t)x; e->oy[b] = (int16_t)y;
  e->dw[b] = (uint8_t)s->w; e->dh[b] = (uint8_t)s->h;
  e->drawn[b] = 1;
  blit(id, x, y);
}
static void ent_center(int id, ent_t* e) {
  const vs_sprite_t* s = spr(id);
  ent_draw(id, e, e->x - s->w / 2, e->y - s->h / 2);
}
static void ent_box(ent_t* e, int x, int y, int w, int h, uint32_t c) {
  int b = g_buf;
  ent_erase(e);
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  e->ox[b] = (int16_t)x; e->oy[b] = (int16_t)y;
  e->dw[b] = (uint8_t)w; e->dh[b] = (uint8_t)h;
  e->drawn[b] = 1;
  fill_rect(x, y, w, h, c);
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
  static const uint8_t s[9] = { VS_ZOMBIE, VS_ZOMBIE, VS_ZOMBIE2, VS_MAN, VS_MANBROWN,
                                VS_MANOLD, VS_WOMAN, VS_HITMAN, VS_ROBOT };
  return s[cls < 0 ? 0 : (cls > 8 ? 8 : cls)];
}
static void elite_at(int x, int y) {
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    enemies[i].act = 1; enemies[i].type = VS_BIG; enemies[i].hp = 40; enemies[i].extra = 1;
    enemies[i].x = (int16_t)x; enemies[i].y = (int16_t)y; enemies[i].vx = enemies[i].vy = 0;
    return;
  }
}
static void spawn_enemy(void) {
  if (alive_enemies() >= ENEMY_CAP) return;
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    int cls = 1 + rnd() % 8;
    // the horde walks in from just outside the arena
    int edge = rnd() % 4;
    int x = (edge == 0) ? -24 : (edge == 1) ? W + 24 : (rnd() % W);
    int y = (edge == 2) ? -24 : (edge == 3) ? H + 24 : (rnd() % H);
    enemies[i].act = 1; enemies[i].type = (uint8_t)enemy_sprite(cls);
    enemies[i].hp = (uint8_t)(2 + cls / 2); enemies[i].extra = 0;
    enemies[i].x = (int16_t)x; enemies[i].y = (int16_t)y;
    enemies[i].vx = enemies[i].vy = 0;
    return;
  }
}
static void add_fx(int id, int x, int y, int life) {
  for (int i = 0; i < MAX_FX; i++) if (!fx[i].act) {
    fx[i].act = 1; fx[i].type = (uint8_t)id; fx[i].x = (int16_t)x; fx[i].y = (int16_t)y;
    fx[i].extra = (uint8_t)life; return;
  }
}
static void drop_loot(int x, int y, int val, int coin) {
  // XP gem: value grows with enemy type; every gem is one cheap 8-row blit
  for (int i = 0; i < MAX_GEM; i++) if (!gems[i].act) {
    gems[i].act = 1; gems[i].x = (int16_t)x; gems[i].y = (int16_t)y;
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
    int val = (t >= VS_WOMAN) ? 5 : (t >= VS_MAN) ? 3 : 1;
    drop_loot(enemies[j].x, enemies[j].y, val, t >= VS_HITMAN);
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
static void weapon_fire(weapon_t* w) {
  const int lv = w->lvl;
  if (w->id == W_WHIP) {
    // slash in front, alternating sides: a wide, short-lived hitbox
    int sx = (face > 0) ? playerX + 4 : playerX - 52;
    int sy = playerY - 10;
    add_fx(VS_SLASH, sx + 23, sy + 10, 7);
    for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
      const vs_sprite_t* s = spr(enemies[j].type);
      if (overlap(sx, sy, 48, 20, enemies[j].x - (int)s->w / 2, enemies[j].y - (int)s->h / 2, s->w, s->h)) {
        enemies[j].hp = (uint8_t)(enemies[j].hp > 8 + lv * 4 ? enemies[j].hp - (8 + lv * 4) : 0);
        if (!enemies[j].hp) kill_enemy(j);
      }
    }
    face = -face;
  } else if (w->id == W_WAND) {
    int best = -1, bd = 1 << 30;
    for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
      int dx = enemies[j].x - playerX, dy = enemies[j].y - playerY;
      int d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
      if (d < bd) { bd = d; best = j; }
    }
    if (best < 0) return;
    int cnt = 1 + lv / 3;
    for (int k = 0; k < cnt; k++) {
      int dx = enemies[best].x - playerX + (k - cnt / 2) * 24, dy = enemies[best].y - playerY;
      int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
      int st = ax > ay ? ax : ay; if (st == 0) st = 1;
      for (int i = 0; i < MAX_SHOT; i++) if (!shots[i].act) {
        shots[i].act = 1; shots[i].type = VS_GEM; shots[i].extra = (uint8_t)(1 + lv / 2);
        shots[i].hp = (uint8_t)(6 + lv * 3);
        shots[i].x = (int16_t)playerX; shots[i].y = (int16_t)playerY;
        shots[i].vx = (int16_t)(dx * 7 / st); shots[i].vy = (int16_t)(dy * 7 / st);
        break;
      }
    }
  } else if (w->id == W_KNIFE) {
    int n = 1 + lv / 2;
    for (int k = 0; k < n; k++) {
      for (int i = 0; i < MAX_SHOT; i++) if (!shots[i].act) {
        shots[i].act = 1; shots[i].type = VS_KNIFE; shots[i].extra = (uint8_t)(1 + lv / 3);
        shots[i].hp = (uint8_t)(5 + lv * 2);
        shots[i].x = (int16_t)playerX; shots[i].y = (int16_t)(playerY - 6 + k * 12);
        shots[i].vx = (int16_t)(face > 0 ? 11 : -11); shots[i].vy = 0;
        break;
      }
    }
  } else if (w->id == W_GARLIC) {
    int r = 26 + lv * 5;
    add_fx(VS_RING, playerX, playerY, 9);
    for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
      int dx = enemies[j].x - playerX, dy = enemies[j].y - playerY;
      if (dx > -r && dx < r && dy > -r && dy < r) {
        enemies[j].hp = (uint8_t)(enemies[j].hp > 2 + lv ? enemies[j].hp - (2 + lv) : 0);
        if (!enemies[j].hp) kill_enemy(j);
      }
    }
  }
}
static void reset_game(void) {
  for (int i = 0; i < MAX_ENEMY; i++) enemies[i].act = 0;
  for (int i = 0; i < MAX_SHOT; i++) shots[i].act = 0;
  for (int i = 0; i < MAX_GEM; i++) gems[i].act = 0;
  for (int i = 0; i < MAX_FX; i++) fx[i].act = 0;
  for (int i = 0; i < MAX_PICK; i++) picks[i].act = 0;
  for (int i = 0; i < 2; i++) pl.drawn[i] = 0;
  wpn[0].id = W_WHIP; wpn[0].lvl = 1; wpn[0].timer = 0; nwpn = 1;
  playerX = W / 2; playerY = H / 2; face = 1;
  hp = 100; maxhp = 100; speed = 5; magnet = 120;
  level_n = 1; xp = 0; xpNeed = 5; coins = 0; kills = 0; iframes = 90;
  frame = 0; spawn_cd = 30; swarm_cd = 900; elite_cd = 2400; elite_pending = 0;
  dash_cd = 0; dash_t = 0;
  sel = 0; dead_t = 0; win_t = 0;
}
static void enter_title(void) {
  reset_game();
  state = 0;
  cmd(2, BG_BASE, FB0, W, H, (uint32_t)W * 4u, 0, 0, 255);
  cmd(2, BG_BASE, FB1, W, H, (uint32_t)W * 4u, 0, 0, 255);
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
  if (state == 0 || state == 2) in_dash = ((++ai_t % 30) < 4);   // start / confirm
}
static void read_input(void) {
  uint32_t raw = (~GPIO_IN) & 7u;
  in_l = (int)(raw & 1u);
  in_r = (int)((raw >> 1) & 1u);
  in_dash = (int)((raw >> 2) & 1u);
  in_u = in_d = 0;
  int c;
  while ((c = uart_get()) >= 0) {
    autoplay = 0;                            // any serial byte takes over control
    if (c == 'a' || c == 'A') in_l = 1;
    else if (c == 'd' || c == 'D') in_r = 1;
    else if (c == 'w' || c == 'W') in_u = 1;
    else if (c == 's' || c == 'S') in_d = 1;
    else if (c == ' ' || c == '\r' || c == '\n' || c == 'f' || c == 'F') in_dash = 1;
  }
  if (autoplay) ai_think();
}

// ---------------------------------------------------------------- update
static void update(void) {
  read_input();
  if (state == 0) {                    // title
    if (in_dash) { reset_game(); state = 1; }
    return;
  }
  if (state == 2) {                    // level-up: game is frozen while choosing
    if (in_l) { sel = (sel + 2) % 3; }
    if (in_r) { sel = (sel + 1) % 3; }
    if (in_dash) { apply_option(opts[sel]); state = 1; iframes = 20; }
    return;
  }
  if (state == 3) {                    // dead
    if (++dead_t > 240 || in_dash) enter_title();
    return;
  }
  if (state == 4) {                    // survived the stage
    if (++win_t > 600 || in_dash) enter_title();
    return;
  }
  frame++;
  if (dash_t) {                        // dashing: fast, invulnerable, keeps facing
    dash_t--;
    playerX += face * speed * 3;
  } else {
    if (in_l) { playerX -= speed; face = -1; }
    if (in_r) { playerX += speed; face = 1; }
    if (in_u) playerY -= speed;
    if (in_d) playerY += speed;
    if (in_dash && dash_cd == 0) { dash_t = 8; dash_cd = 45; iframes = 24; }
  }
  if (dash_cd) dash_cd--;
  if (iframes) iframes--;
  if (playerX < 16) playerX = 16;
  if (playerX > W - 16) playerX = W - 16;
  if (playerY < 40) playerY = 40;
  if (playerY > H - 16) playerY = H - 16;

  if (frame >= 18000u && state == 1) { state = 4; win_t = 0; return; }   // 5 minutes

  // spawn pressure ramps well past the kill rate so the horde saturates at
  // ENEMY_CAP - that ceiling is the number this demo exists to measure
  if (--spawn_cd == 0) {
    int n = 2 + (int)(frame / 600);
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) spawn_enemy();
    spawn_cd = 8 - (int)(frame / 1200);
    if (spawn_cd < 2) spawn_cd = 2;
  }
  if (--swarm_cd == 0) {
    int cx = rnd() % W, cy = rnd() % H;
    for (int i = 0; i < 26; i++) {
      int a = i * 512 / 26;
      elite_at(cx + (a - 256) * 3 / 2, cy + (256 - a) * 2 / 3);   // rough ring placement
    }
    swarm_cd = 1500;
  }
  if (--elite_cd == 0) { elite_at((rnd() % 2) ? -20 : W + 20, rnd() % H); elite_cd = 2700; }

  // enemies: walk at the player, touch damage, knock back on contact
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    const vs_sprite_t* s = spr(enemies[i].type);
    int elite = enemies[i].extra;
    int spd = elite ? 1 : (enemies[i].type == VS_HITMAN || enemies[i].type == VS_ROBOT) ? 3 : 2;
    int dx = playerX - enemies[i].x, dy = playerY - enemies[i].y;
    if (dx > spd) dx = spd; else if (dx < -spd) dx = -spd;
    if (dy > spd) dy = spd; else if (dy < -spd) dy = -spd;
    enemies[i].x += (int16_t)dx; enemies[i].y += (int16_t)dy;
    if (overlap(playerX - 8, playerY - 6, 16, 12,
                enemies[i].x - (int)s->w / 2, enemies[i].y - (int)s->h / 2, s->w, s->h)) {
      player_hit(elite ? 14 : 6);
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
      const vs_sprite_t* s = spr(enemies[j].type);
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
      gems[i].x += (int16_t)(dx > 0 ? 3 : (dx < 0 ? -3 : 0));
      gems[i].y += (int16_t)(dy > 0 ? 3 : (dy < 0 ? -3 : 0));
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
      picks[i].x += (int16_t)(dx > 0 ? 3 : (dx < 0 ? -3 : 0));
      picks[i].y += (int16_t)(dy > 0 ? 3 : (dy < 0 ? -3 : 0));
    }
    if (overlap(playerX - 10, playerY - 8, 20, 16, picks[i].x - 5, picks[i].y - 5, 10, 10)) {
      if (picks[i].type == VS_COIN) coins++;
      else if (picks[i].type == VS_ROAST) { hp += 30; if (hp > maxhp) hp = maxhp; }
      else if (picks[i].type == VS_CHEST) {              // chest: a free level-up
        xp = xpNeed - 1;
        for (int g = 0; g < 6; g++) {
          for (int q = 0; q < MAX_GEM; q++) if (!gems[q].act) {
            gems[q].act = 1; gems[q].x = (int16_t)(playerX + rnd() % 60 - 30);
            gems[q].y = (int16_t)(playerY + rnd() % 60 - 30); gems[q].extra = 5;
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
      picks[p].act = 1; picks[p].x = (int16_t)playerX; picks[p].y = (int16_t)(playerY + 40);
      picks[p].type = VS_CHEST; picks[p].vx = picks[p].vy = 0; picks[p].extra = 0; break;
    }
    elite_pending = 0;
  }
  if ((frame % 900u) == 0u) {
    for (int p = 0; p < MAX_PICK; p++) if (!picks[p].act) {
      picks[p].act = 1; picks[p].x = (int16_t)(40 + rnd() % (W - 80)); picks[p].y = (int16_t)(60 + rnd() % (H - 120));
      picks[p].type = VS_ROAST; picks[p].vx = picks[p].vy = 0; picks[p].extra = 0; break;
    }
  }

  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) if (--fx[i].extra == 0) fx[i].act = 0;
}

// ---------------------------------------------------------------- draw
static const char* opt_name(int o) {
  switch (o) {
    case UP_NEW_WHIP:  return "NEW WEAPON: WHIP";
    case UP_NEW_WAND:  return "NEW WEAPON: WAND";
    case UP_NEW_KNIFE: return "NEW WEAPON: KNIFE";
    case UP_NEW_GARLIC:return "NEW WEAPON: GARLIC";
    case UP_WLV:       return "WEAPON LEVEL UP";
    case UP_MAXHP:     return "MAX HP +20";
    case UP_SPEED:     return "MOVE SPEED +1";
    default:           return "PICKUP RANGE +";
  }
}
static void draw_hud(void) {
  // XP bar across the top, exactly like the reference game
  int pct = xpNeed ? xp * 100 / xpNeed : 0;
  if (pct > 100) pct = 100;
  hud_bar(0, 0, W, 6, pct, 0xff202830u, 0xff58c8ffu);
  hud_text(6, 10, "LV"); hud_num(30, 10, (uint32_t)level_n, 3);
  uint32_t t = frame / 60u;
  hud_num(W / 2 - 20, 10, t / 60u, 2); hud_text(W / 2 - 4, 10, ":"); hud_num(W / 2 + 4, 10, t % 60u, 2);
  hud_text(W - 150, 10, "KILL"); hud_num(W - 102, 10, kills, 5);
  hud_text(W - 66, 10, "G"); hud_num(W - 50, 10, coins, 4);

  // health bar floats over the player, as in the reference game; skipped when it
  // would land in the top HUD band (the bar would keep clipping the bars/labels)
  int hw = 34, hx = playerX - hw / 2, hy = playerY - 24;
  if (hy > 26) hud_bar(hx, hy, hw, 4, hp * 100 / maxhp, 0xff501818u, 0xff54e070u);
  hud_text(6, H - 14, "ENEM"); hud_num(46, H - 14, (uint32_t)alive_enemies(), 4);
  hud_text(92, H - 14, "SPR"); hud_num(124, H - 14, (uint32_t)g_drawn, 4);
}
static void draw(void) {
  g_drawn = 0; g_cmds = 0;
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) ent_erase(&enemies[i]);
  for (int i = 0; i < MAX_SHOT; i++) if (!shots[i].act) ent_erase(&shots[i]);
  for (int i = 0; i < MAX_GEM; i++) if (!gems[i].act) ent_erase(&gems[i]);
  for (int i = 0; i < MAX_FX; i++) if (!fx[i].act) ent_erase(&fx[i]);
  for (int i = 0; i < MAX_PICK; i++) if (!picks[i].act) ent_erase(&picks[i]);

  for (int i = 0; i < MAX_GEM; i++) if (gems[i].act) ent_center(VS_GEM, &gems[i]);
  for (int i = 0; i < MAX_PICK; i++) if (picks[i].act) ent_center(picks[i].type, &picks[i]);
  for (int i = 0; i < MAX_FX; i++) if (fx[i].act) ent_center(fx[i].type, &fx[i]);
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) ent_center(enemies[i].type, &enemies[i]);
  for (int i = 0; i < MAX_SHOT; i++) if (shots[i].act) ent_center(shots[i].type, &shots[i]);

  if (state != 3 && state != 4 && (iframes == 0 || (frame & 4))) ent_center(VS_PLAYER, &pl);
  else ent_erase(&pl);

  if (state == 1 || state == 2) draw_hud();

  if (state == 0) {
    hud_text(W / 2 - 76, 150, "SURVIVORS");
    hud_text(W / 2 - 140, 200, "KEY1/KEY2 WALK   KEY3 DASH");
    hud_text(W / 2 - 156, 226, "SERIAL: A/D/W/S MOVE, SPACE DASH");
    hud_text(W / 2 - 108, 252, "PRESS KEY3 TO START THE RUN");
    hud_text(W / 2 - 148, 300, "SURVIVE 5:00 - WEAPONS FIRE BY THEMSELVES");
  } else if (state == 2) {
    hud_text(W / 2 - 60, 150, "LEVEL UP!");
    for (int i = 0; i < 3; i++) {
      int x = 40 + i * 200, y = 190, w = 180, h = 76;
      restore(x, y, w, h);
      fill_rect(x, y, w, h, i == sel ? 0xff2b4a6a : 0xff202028);
      fill_rect(x, y, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      fill_rect(x, y + h - 2, w, 2, i == sel ? 0xff7fe0ff : 0xff505058);
      const char* nm = opt_name(opts[i]);
      int len = 0; for (const char* p = nm; *p; p++) len++;
      hud_text(x + (w - len * 8) / 2, y + 16, nm);
      if (i == sel) hud_text(x + (w - 88) / 2, y + 40, "PRESS KEY3");
    }
  } else if (state == 3) {
    hud_text(W / 2 - 60, H / 2 - 30, "YOU DIED");
    hud_text(W / 2 - 132, H / 2 + 4, "PRESS KEY3 FOR A NEW RUN");
  } else if (state == 4) {
    hud_text(W / 2 - 76, H / 2 - 30, "YOU SURVIVED");
    hud_text(W / 2 - 124, H / 2 + 4, "KILLS");
    hud_num(W / 2 - 60, H / 2 + 4, kills, 5);
  }
}

void main(void) {
  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107; REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;
  puts_("\r\nSURVIVORS - Vampire-Survivors style horde (CC0 art Kenney Topdown Shooter)\r\n");
  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) { puts_("ID FAIL\r\n"); for (;;) {} }
  uint32_t t0 = tick_();
  while (!(B(4) & 8) || !(V(4) & 4)) if ((uint32_t)(tick_() - t0) > 200000000u) break;

  g_front = FB0; g_back = FB1; g_buf = 1;
  cmd(2, BG_BASE, FB0, W, H, (uint32_t)W * 4u, 0, 0, 255);
  cmd(2, BG_BASE, FB1, W, H, (uint32_t)W * 4u, 0, 0, 255);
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
    M(0) = 0x0dd00008u; M(4) = frame; M(8) = kills; M(12) = (uint32_t)alive_enemies();
    M(16) = (uint32_t)level_n;
    if (n >= 600u) {                    // fixed 600-frame measurement window
      uint32_t du = tDrawSum / n / 100u, cm = cmdSum / n;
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
      puts_("\r\n");
      tDrawSum = 0; tPresSum = 0; cmdSum = 0; n = 0;
    }
  }
}
