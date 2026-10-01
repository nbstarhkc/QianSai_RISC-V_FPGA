// Thunder-Fighter style vertical shooter, written for this board.
//
// Rendering model: a starfield backdrop (loaded from flash into DDR) is painted
// once; every moving thing restores its previous rectangle from that backdrop
// (one op=2) and then draws itself (one op=3), so a full-screen scrolling
// starfield costs ~3 ms/frame instead of re-writing 1.2 MB. The RISC-V core
// never writes a pixel. Art: Kenney.nl "Space Shooter Extension" (CC0) sliced by
// tools/make_shmup_assets.py; font: public-domain font8x8.
#include <stdint.h>
#include "soc.h"
#include "sh_sprites.h"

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
#define BG_BASE 0x00400000u          // backdrop, copied from flash by the loader

extern const unsigned char _binary_sh_atlas_bin_start[];
extern const unsigned char _binary_qb_font_bin_start[];
#define ATLAS ((uint32_t)(uintptr_t)_binary_sh_atlas_bin_start)
#define FONT  ((uint32_t)(uintptr_t)_binary_qb_font_bin_start)

#define MAX_ENEMY 14
#define MAX_PB 28
#define MAX_EB 20
#define MAX_BOOM 6
#define MAX_MET 5
#define NSTARS 140

enum { S_PLAYER, S_ENEMY1, S_ENEMY2, S_ENEMY3, S_ENEMY4, S_BULLET, S_EBULLET,
       S_MISSILE, S_METEOR1, S_METEOR2, S_BOOM1, S_BOOM2, S_BOOM3, S_BOOM4 };

typedef struct {
  int16_t x, y, vx, vy;
  int16_t ox[2], oy[2];        // top-left where it was last painted, per buffer
  uint8_t dw[2], dh[2];        // its size at that time (frames differ in size)
  uint8_t hp, type, act, drawn[2];
} ent_t;

static ent_t enemies[MAX_ENEMY], pbul[MAX_PB], ebul[MAX_EB], mets[MAX_MET], booms[MAX_BOOM], pl;
static uint8_t boom_f[MAX_BOOM];
static int16_t star_x[NSTARS], star_y[NSTARS];
static uint8_t star_b[NSTARS];

static int playerX = W / 2, playerY = 400, lives = 3, invuln, fire_cd;
static uint32_t score, wave, frame, spawn_cd, gameover;
static uint32_t g_back, g_front;
static int g_buf;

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
  uint32_t t = tick_();
  while (!(B(4) & 2)) if ((uint32_t)(tick_() - t) > 200000000u) { puts_("CMD TIMEOUT\r\n"); for (;;) {} }
  if (B(4) & 4) {
    puts_("CMD ERR code="); hex_(B(0x34)); puts_(" op="); hex_(op);
    puts_(" src="); hex_(src); puts_(" dst="); hex_(dst);
    puts_(" w="); hex_(w); puts_(" h="); hex_(h); puts_("\r\n");
    for (;;) {}
  }
}
static const sh_sprite_t* spr(int id) { return &SH_SPRITES[id]; }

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
  const sh_sprite_t* s = spr(id);
  if (x < 0 || y < 0 || x + (int)s->w > W || y + (int)s->h > H) return;
  cmd(3, ATLAS + (uint32_t)s->y * SH_ATLAS_W * 4u,
      g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
      s->w, s->h, SH_ATLAS_W * 4u, 0, 0, 255);
}
// erase where this entity was drawn in the current buffer, then draw it.
// The stored size is used for the erase, so a different frame or a reused slot
// with a differently sized sprite still clears completely.
static void ent_erase(ent_t* e) {
  int b = g_buf;
  if (!e->drawn[b]) return;
  restore(e->ox[b], e->oy[b], e->dw[b], e->dh[b]);
  e->drawn[b] = 0;
}
static void ent_draw(int id, ent_t* e, int x, int y) {
  const sh_sprite_t* s = spr(id);
  int b = g_buf;
  ent_erase(e);
  if (x < 0 || y < 0 || x + (int)s->w > W || y + (int)s->h > H) return;
  e->ox[b] = (int16_t)x; e->oy[b] = (int16_t)y;
  e->dw[b] = (uint8_t)s->w; e->dh[b] = (uint8_t)s->h;
  e->drawn[b] = 1;
  blit(id, x, y);
}
static void ent_center(int id, ent_t* e) {
  const sh_sprite_t* s = spr(id);
  ent_draw(id, e, e->x - s->w / 2, e->y - s->h / 2);
}
// Entities that just died/left keep their drawn[] flags: erase them here, in
// whichever buffer they were last painted (each buffer is visited every other
// frame, so two passes clean both).
static void ent_cleanup(ent_t* e) { ent_erase(e); }

// text that lives on the backdrop: restore the glyph cells, then draw
static void hud_text(int x, int y, const char* t) {
  int n = 0;
  for (const char* p = t; *p; p++) n++;
  restore(x, y, n * 8, 8);
  for (; *t; t++, x += 8) {
    int c = (unsigned char)*t;
    if (c < 32 || c > 126) continue;
    cmd(3, FONT + (uint32_t)(c - 32) * 256u, g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
        8, 8, 32u, 0, 0, 255);
  }
}
static void hud_num(int x, int y, uint32_t v, int digits) {
  char b[12];
  for (int i = digits - 1; i >= 0; i--) { b[i] = (char)('0' + (v % 10)); v /= 10; }
  b[digits] = 0;
  hud_text(x, y, b);
}
static void hud_lives(void) {
  restore(480, 16, 160, 64);          // must fit inside the 640-px row
  for (int i = 0; i < lives && i < 5; i++) blit(S_PLAYER, W - 40 - i * 42 - 31, 18);
}

// ---------------------------------------------------------------- game
static int rnd_state = 20260912;
static int rnd(void) { rnd_state = rnd_state * 1103515245 + 12345; return (rnd_state >> 16) & 0x7fff; }

static void init_stars(void) {
  for (int i = 0; i < NSTARS; i++) {
    star_x[i] = (int16_t)(rnd() % W);
    star_y[i] = (int16_t)(rnd() % H);
    star_b[i] = (uint8_t)(rnd() % 3);
  }
}
static void draw_stars(void) {
  for (int i = 0; i < NSTARS; i++) {
    int x = star_x[i], y = star_y[i];
    int oy = y - 6;                       // this buffer was painted 2 frames ago
    uint32_t col = star_b[i] == 2 ? 0xffffffffu : (star_b[i] == 1 ? 0xffc8c8ffu : 0xff8888c8u);
    if (oy < 0) restore(x, oy + H, 2, 2); else restore(x, oy, 2, 2);
    fill_rect(x, y, 2, 2, col);
    star_y[i] = (int16_t)(y + 3 >= H ? y + 3 - H : y + 3);
  }
}

static void add_boom(int x, int y) {
  for (int i = 0; i < MAX_BOOM; i++) if (!booms[i].act) {
    booms[i].act = 1; booms[i].x = (int16_t)x; booms[i].y = (int16_t)y;
    booms[i].type = S_BOOM1; boom_f[i] = 0;   // keep drawn[]: erases the previous use
    return;
  }
}
static void spawn_enemy(void) {
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) {
    int t = (wave < 3) ? 1 : 1 + (rnd() % 4);
    int hp = (t == 1) ? 1 : (t == 2) ? 2 : (t == 3) ? 3 : 5;
    enemies[i].act = 1; enemies[i].type = (uint8_t)t; enemies[i].hp = (uint8_t)hp;
    enemies[i].x = (int16_t)(48 + rnd() % (W - 96));
    enemies[i].y = -80;
    // mostly straight descent; the sideways component starts at 0 and the
    // update loop steers toward the player occasionally (Thunder-Fighter feel)
    enemies[i].vx = ((rnd() % 4) == 0) ? (int16_t)((rnd() & 1) ? 1 : -1) : 0;
    enemies[i].vy = (int16_t)(2 + wave / 6 + rnd() % 2);
    if (enemies[i].vy > 5) enemies[i].vy = 5;
    return;
  }
}
static void spawn_meteor(void) {
  for (int i = 0; i < MAX_MET; i++) if (!mets[i].act) {
    mets[i].act = 1; mets[i].type = (uint8_t)((rnd() & 1) ? S_METEOR1 : S_METEOR2);
    mets[i].hp = 3;
    mets[i].x = (int16_t)(48 + rnd() % (W - 96)); mets[i].y = -80;
    mets[i].vx = 0; mets[i].vy = (int16_t)(2 + rnd() % 2);
    return;
  }
}
static void shoot(void) {
  if (fire_cd) return;
  int n = 0;
  for (int i = 0; i < MAX_PB && n < 2; i++) if (!pbul[i].act) {
    pbul[i].act = 1;
    pbul[i].x = (int16_t)(playerX + (n ? 22 : -22)); pbul[i].y = (int16_t)(playerY - 34);
    pbul[i].vy = -16; pbul[i].vx = 0; n++;
  }
  fire_cd = 7;
}
static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}
static void player_die(void) {
  add_boom(playerX, playerY);
  invuln = 150;                 // ~2.5 s at 60 fps
  if (lives) lives--;
  if (!lives) gameover = 1;
  // Sweep the neighbourhood: otherwise a respawn inside a swarm loses the next
  // lives back to back.
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    int dx = enemies[i].x - playerX, dy = enemies[i].y - playerY;
    if (dx > -140 && dx < 140 && dy > -160 && dy < 160) { add_boom(enemies[i].x, enemies[i].y); enemies[i].act = 0; }
  }
  for (int i = 0; i < MAX_MET; i++) if (mets[i].act) {
    int dx = mets[i].x - playerX, dy = mets[i].y - playerY;
    if (dx > -140 && dx < 140 && dy > -160 && dy < 160) { add_boom(mets[i].x, mets[i].y); mets[i].act = 0; }
  }
  for (int i = 0; i < MAX_EB; i++) if (ebul[i].act) {
    int dx = ebul[i].x - playerX, dy = ebul[i].y - playerY;
    if (dx > -80 && dx < 80 && dy > -200 && dy < 80) ebul[i].act = 0;
  }
  playerX = W / 2;    // drawn[] is left intact so the old rect gets erased
}
static void reset_game(void) {
  for (int i = 0; i < MAX_ENEMY; i++) enemies[i].act = 0;
  for (int i = 0; i < MAX_PB; i++) pbul[i].act = 0;
  for (int i = 0; i < MAX_EB; i++) ebul[i].act = 0;
  for (int i = 0; i < MAX_MET; i++) mets[i].act = 0;
  for (int i = 0; i < MAX_BOOM; i++) booms[i].act = 0;
  playerX = W / 2; playerY = 400; lives = 3; score = 0; wave = 1;
  spawn_cd = 40; invuln = 120; gameover = 0; fire_cd = 0;
  pl.drawn[0] = pl.drawn[1] = 0;
  // repaint the static backdrop over both buffers: wipes any leftovers
  cmd(2, BG_BASE, FB0, W, H, (uint32_t)W * 4u, 0, 0, 255);
  cmd(2, BG_BASE, FB1, W, H, (uint32_t)W * 4u, 0, 0, 255);
}

static void update(void) {
  uint32_t k = (~GPIO_IN) & 7u;
  frame++;
  if (gameover) { if (k & 4u) reset_game(); return; }

  if (k & 1u) playerX -= 7;
  if (k & 2u) playerX += 7;
  if (playerX < 40) playerX = 40;
  if (playerX > W - 40) playerX = W - 40;
  if (fire_cd) fire_cd--;
  if (k & 4u) shoot();
  if (invuln) invuln--;

  if (--spawn_cd == 0) {
    int count = 1 + (rnd() % 2) + (wave > 6);
    for (int i = 0; i < count; i++) { if (rnd() % 6 == 0) spawn_meteor(); else spawn_enemy(); }
    spawn_cd = (wave < 8) ? (34 - wave * 2) : 16;
    if (spawn_cd < 12) spawn_cd = 12;
    wave++;
  }

  for (int i = 0; i < MAX_PB; i++) if (pbul[i].act) {
    pbul[i].y += pbul[i].vy;
    if (pbul[i].y < -30) { pbul[i].act = 0; continue; }
    for (int j = 0; j < MAX_ENEMY; j++) if (enemies[j].act) {
      const sh_sprite_t* es = spr(enemies[j].type);
      if (overlap(pbul[i].x - 7, pbul[i].y - 12, 14, 24,
                  enemies[j].x - es->w / 2, enemies[j].y - es->h / 2, es->w, es->h)) {
        pbul[i].act = 0;
        if (--enemies[j].hp == 0) { add_boom(enemies[j].x, enemies[j].y); score += 10; enemies[j].act = 0; }
        break;
      }
    }
    if (!pbul[i].act) continue;
    for (int j = 0; j < MAX_MET; j++) if (mets[j].act) {
      const sh_sprite_t* ms = spr(mets[j].type);
      if (overlap(pbul[i].x - 7, pbul[i].y - 12, 14, 24,
                  mets[j].x - ms->w / 2, mets[j].y - ms->h / 2, ms->w, ms->h)) {
        pbul[i].act = 0;
        if (--mets[j].hp == 0) { add_boom(mets[j].x, mets[j].y); score += 5; mets[j].act = 0; }
        break;
      }
    }
  }

  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) {
    if ((frame + i * 13) % 100 == 0 && enemies[i].y > 0 && enemies[i].y < H - 120) {
      if (playerX > enemies[i].x + 20) enemies[i].vx = 2;
      else if (playerX < enemies[i].x - 20) enemies[i].vx = -2;
    }
    enemies[i].y += enemies[i].vy;
    enemies[i].x += enemies[i].vx;
    if (enemies[i].x < 48 || enemies[i].x > W - 48) enemies[i].vx = -enemies[i].vx;
    if (enemies[i].y > H + 90) { enemies[i].act = 0; continue; }
    if ((frame + i * 7) % 80 == 0) {
      for (int b = 0; b < MAX_EB; b++) if (!ebul[b].act) {
        ebul[b].act = 1;
        ebul[b].x = enemies[i].x; ebul[b].y = (int16_t)(enemies[i].y + 30);
        ebul[b].vy = (int16_t)(5 + wave / 5); ebul[b].vx = 0; break;
      }
    }
    const sh_sprite_t* es = spr(enemies[i].type);
    if (!invuln && overlap(playerX - 26, playerY - 24, 52, 48,
                           enemies[i].x - es->w / 2, enemies[i].y - es->h / 2, es->w, es->h)) {
      enemies[i].act = 0; player_die();
    }
  }

  for (int i = 0; i < MAX_MET; i++) if (mets[i].act) {
    mets[i].y += mets[i].vy; mets[i].x += mets[i].vx;
    if (mets[i].x < 48 || mets[i].x > W - 48) mets[i].vx = -mets[i].vx;
    if (mets[i].y > H + 90) { mets[i].act = 0; continue; }
    const sh_sprite_t* ms = spr(mets[i].type);
    if (!invuln && overlap(playerX - 26, playerY - 24, 52, 48,
                           mets[i].x - ms->w / 2, mets[i].y - ms->h / 2, ms->w, ms->h)) {
      mets[i].act = 0; player_die();
    }
  }

  for (int i = 0; i < MAX_EB; i++) if (ebul[i].act) {
    ebul[i].y += ebul[i].vy;
    if (ebul[i].y > H + 20) { ebul[i].act = 0; continue; }
    if (!invuln && overlap(playerX - 20, playerY - 18, 40, 36, ebul[i].x - 6, ebul[i].y - 8, 12, 16)) {
      ebul[i].act = 0; player_die();
    }
  }

  for (int i = 0; i < MAX_BOOM; i++) if (booms[i].act) {
    if (++boom_f[i] >= 12) { booms[i].act = 0; continue; }
    booms[i].type = (uint8_t)(S_BOOM1 + (boom_f[i] / 3 > 3 ? 3 : boom_f[i] / 3));
  }
}

static void draw(void) {
  draw_stars();
  for (int i = 0; i < MAX_MET; i++) if (!mets[i].act) ent_cleanup(&mets[i]);
  for (int i = 0; i < MAX_ENEMY; i++) if (!enemies[i].act) ent_cleanup(&enemies[i]);
  for (int i = 0; i < MAX_EB; i++) if (!ebul[i].act) ent_cleanup(&ebul[i]);
  for (int i = 0; i < MAX_PB; i++) if (!pbul[i].act) ent_cleanup(&pbul[i]);
  for (int i = 0; i < MAX_BOOM; i++) if (!booms[i].act) ent_cleanup(&booms[i]);
  for (int i = 0; i < MAX_MET; i++) if (mets[i].act) ent_center(mets[i].type, &mets[i]);
  for (int i = 0; i < MAX_ENEMY; i++) if (enemies[i].act) ent_center(enemies[i].type, &enemies[i]);
  for (int i = 0; i < MAX_EB; i++) if (ebul[i].act) ent_center(S_EBULLET, &ebul[i]);
  if (!gameover && (invuln == 0 || (frame & 4))) ent_draw(S_PLAYER, &pl, playerX - 31, playerY - 30);
  else if (pl.drawn[g_buf]) { restore(pl.ox[g_buf], pl.oy[g_buf], 63, 60); pl.drawn[g_buf] = 0; }
  for (int i = 0; i < MAX_PB; i++) if (pbul[i].act) ent_center(S_BULLET, &pbul[i]);
  for (int i = 0; i < MAX_BOOM; i++) if (booms[i].act) ent_center(booms[i].type, &booms[i]);
  hud_text(16, 12, "SCORE"); hud_num(88, 12, score, 6);
  hud_text(16, 26, "WAVE");  hud_num(88, 26, wave, 3);
  hud_lives();
  if (gameover) {
    hud_text(W / 2 - 72, H / 2 - 24, "GAME OVER");
    hud_text(W / 2 - 168, H / 2 + 8, "PRESS FIRE (KEY3) TO RESTART");
  }
}

void main(void) {
  REG(SYSTEM_UART_0_IO_CTRL + 8) = 107; REG(SYSTEM_UART_0_IO_CTRL + 12) = 7;
  puts_("\r\nQUANTUM THUNDER - command-driven shmup (CC0 art by Kenney.nl)\r\n");
  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) { puts_("ID FAIL\r\n"); for (;;) {} }
  uint32_t t0 = tick_();
  while (!(B(4) & 8) || !(V(4) & 4)) if ((uint32_t)(tick_() - t0) > 200000000u) break;

  g_front = FB0; g_back = FB1; g_buf = 1;
  // paint the static backdrop into both buffers
  cmd(2, BG_BASE, FB0, W, H, (uint32_t)W * 4u, 0, 0, 255);
  cmd(2, BG_BASE, FB1, W, H, (uint32_t)W * 4u, 0, 0, 255);
  V(8) = g_front; barrier_(); V(12) = 1;

  init_stars();
  reset_game();
  uint32_t tDrawSum = 0, tPresSum = 0;
  for (;;) {
    uint32_t ta = tick_();
    update();
    draw();
    uint32_t tb = tick_();
    barrier_();
    V(8) = g_back; barrier_(); V(12) = 1;
    uint32_t t = tick_();
    while (V(4) & 2) if ((uint32_t)(tick_() - t) > 100000000u) { puts_("PRESENT TIMEOUT\r\n"); for (;;) {} }
    uint32_t tc = tick_();
    tDrawSum += tb - ta; tPresSum += tc - tb;
    uint32_t tmp = g_front; g_front = g_back; g_back = tmp;
    g_buf ^= 1;
    M(0) = 0x0dd00005u; M(4) = frame; M(8) = score; M(12) = lives; M(16) = wave;
    if ((frame % 120u) == 0u) {
      puts_("SHMUP frame="); hex_(frame);
      puts_(" score="); hex_(score);
      puts_(" lives="); hex_((uint32_t)lives);
      puts_(" wave="); hex_(wave);
      puts_(" UF="); hex_(V(0x18));
      puts_(" AXIE="); hex_(V(0x1c));
      puts_(" gpio="); hex_(GPIO_IN & 0xffu);
      puts_(" key="); hex_((~GPIO_IN) & 7u);
      puts_(" px="); hex_((uint32_t)playerX);
      puts_(" e0="); {
        int n = 0;
        for (int i = 0; i < MAX_ENEMY && n < 3; i++) if (enemies[i].act) {
          puts_("["); hex_(enemies[i].x); puts_(","); hex_(enemies[i].y);
          puts_(","); hex_((uint32_t)(enemies[i].vx & 0xffff)); puts_(",");
          hex_((uint32_t)(enemies[i].vy & 0xffff)); puts_("]"); n++;
        }
      }
      puts_(" draw_us="); hex_(tDrawSum / 120u / 100u);
      puts_(" present_us="); hex_(tPresSum / 120u / 100u);
      puts_("\r\n");
      tDrawSum = 0; tPresSum = 0;
    }
  }
}
