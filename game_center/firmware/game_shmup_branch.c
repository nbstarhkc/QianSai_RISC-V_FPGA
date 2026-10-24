// Thunder-Fighter style vertical shooter, written for this board.
//
// Rendering model: a starfield backdrop (loaded from flash into DDR) is painted
// once; every moving thing restores its previous rectangle from that backdrop
// (one op=2) and then draws itself (one op=3), so a full-screen scrolling
// starfield costs ~3 ms/sh_frame instead of re-writing 1.2 MB. The RISC-V core
// never writes a pixel. Art: Kenney.nl "Space Shooter Extension" (CC0) sliced by
// tools/make_shmup_assets.py; font: public-domain font8x8.
#include "game.h"
#include "gc_common.h"
#include "gc_assets.h"
#include "sh_sprites.h"

/* The branch ran this game with a 640x480 scanout and its own opcode map.
   On the game-center RTL the panel is 640x360 and COPY/BLEND have main's
   semantics, so this file keeps the branch game logic but adapts only the
   low-level transport:
     branch op=2 copy       -> main op=2 COPY
     branch op=3 colour key -> main op=2 COPY with flags[0]
     branch op=1 fill       -> main op=1 FILL
   The static starfield lives in FB2; the game uses FB0/FB1 as a true
   double buffer (FB2 is not queued to the scanout here). */
/* Private static-starfield buffer. The 640x480 demo branch reuses 0x00400000
   as FB1; the five ported games are not part of that demo. */
#undef FB2
#define FB2 0x00400000u
#define BG_BASE FB2
#define ATLAS_DST 0x003e0000u
#define FONT_DST  0x003f6000u

#define ATLAS ATLAS_DST
#define FONT  FONT_DST

#define SH_GC_DDR __attribute__((section(".gcram")))

#define SH_MAX_ENEMY 14
#define SH_MAX_PB 28
#define SH_MAX_EB 20
#define SH_MAX_BOOM 6
#define SH_MAX_MET 5
#define SH_NSTARS 140

enum { S_PLAYER, S_ENEMY1, S_ENEMY2, S_ENEMY3, S_ENEMY4, S_BULLET, S_EBULLET,
       S_MISSILE, S_METEOR1, S_METEOR2, S_BOOM1, S_BOOM2, S_BOOM3, S_BOOM4 };

typedef struct {
  int16_t x, y, vx, vy;
  int16_t ox[2], oy[2];        // top-left where it was last painted, per buffer
  uint8_t dw[2], dh[2];        // its size at that time (sh_frames differ in size)
  uint8_t hp, type, act, drawn[2];
} ent_t;

static ent_t enemies[SH_MAX_ENEMY] SH_GC_DDR, pbul[SH_MAX_PB] SH_GC_DDR,
             ebul[SH_MAX_EB] SH_GC_DDR, mets[SH_MAX_MET] SH_GC_DDR,
             booms[SH_MAX_BOOM] SH_GC_DDR, pl SH_GC_DDR;
static uint8_t boom_f[SH_MAX_BOOM] SH_GC_DDR;
static int16_t star_x[SH_NSTARS] SH_GC_DDR, star_y[SH_NSTARS] SH_GC_DDR;
static uint8_t star_b[SH_NSTARS] SH_GC_DDR;

static int playerX = W / 2, playerY = H - 46, lives = 3, invuln, fire_cd;
static uint32_t sh_score, wave, sh_frame, spawn_cd, gameover;
static uint32_t g_back, g_front;
static int g_buf;
static uint8_t sh_in_left, sh_in_right, sh_in_fire;
static int sh_ax;                  /* analogue stick X, Q8 screen space */
static uint8_t sh_assets_ready;
static uint8_t sh_full[2];
static uint8_t sh_in_restart;
static uint32_t sh_saved_triple;   /* the launcher runs with triple buffering */

// ---------------------------------------------------------------- low level
static uint32_t tick_(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }
static void barrier_(void) { barrier(); }

/* Branch command transport -> the proven game-center driver. The wrapper is
   deliberately one-for-one so the original game logic above it stays intact. */
static void cmd(uint32_t op, uint32_t src, uint32_t dst, uint32_t w, uint32_t h,
                uint32_t ss, uint32_t color, uint32_t key, uint32_t alpha) {
  (void)alpha;
  if (op == 1u) {
    blit(OP_FILL, 0u, dst, w, h, 4u, STRIDE, color, 0u, 0u);
  } else if (op == 2u) {
    blit(OP_COPY, src, dst, w, h, ss, STRIDE, 0u, key, 0u);
  } else if (op == 3u) {
    /* main's colour key is COPY plus flags[0]; key is the low 24-bit RGB. */
    blit(OP_COPY, src, dst, w, h, ss, STRIDE, 0u, key, 1u);
  } else {
    blit(OP_BLEND, src, dst, w, h, ss, STRIDE, color, key, 0u);
  }
}

/* The branch embedded a 640x480 starfield, which does not fit in main's
   five-megabyte application window. Generate the same kind of backdrop once
   into FB2: a dark vertical gradient plus deterministic stars. The game code
   still restores every erased rectangle from FB2 exactly as it did on the
   branch, so gameplay and sprite rendering remain the original ones. */
static uint32_t sh_bg_rnd;
static uint32_t sh_bg_rand(void) {
  sh_bg_rnd = sh_bg_rnd * 1103515245u + 12345u;
  return (sh_bg_rnd >> 16) & 0x7fffu;
}
static void sh_make_backdrop(void) {
  sh_bg_rnd = 0x51a7c0deu;
  volatile uint32_t *fb = (volatile uint32_t *)(uintptr_t)BG_BASE;
  for (uint32_t y = 0; y < H; y++) {
    uint32_t base = 0xff05070fu + ((y * 10u / H) << 8);
    for (uint32_t x = 0; x < W; x++)
      fb[y * STRIDE / 4u + x] = base;
  }
  for (int i = 0; i < 900; i++) {
    uint32_t x = sh_bg_rand() % W, y = sh_bg_rand() % H;
    uint32_t c = (i % 19 == 0) ? 0xffffffffu :
                 (i % 5 == 0)  ? 0xffc8c8ffu : 0xff8888c8u;
    fb[y * STRIDE / 4u + x] = c;
    if (i % 3 == 0 && x + 1u < W) fb[y * STRIDE / 4u + x + 1u] = c;
  }
  sync_cache();
  barrier_();
}

static void sh_upload_assets(void) {
  if (!sh_assets_ready) {
    if (gc_inflate(_binary_gc_sh_atlas_z_bin_start, GC_SH_ATLAS_Z,
                   (void *)(uintptr_t)ATLAS_DST,
                   (uint32_t)SH_ATLAS_W * SH_ATLAS_H * 4u, 0) != (int)(SH_ATLAS_W * SH_ATLAS_H * 4u)) fail(0x51);
    if (gc_inflate(_binary_gc_ascii8_z_bin_start, GC_ASCII8_Z,
                   (void *)(uintptr_t)FONT_DST, 95u * 64u * 4u, 0) != 95 * 64 * 4) fail(0x52);
    sh_assets_ready = 1;
    report("shmup_atlas=", SH_ATLAS_W * SH_ATLAS_H * 4u);
  }
  /* The backdrop lives in FB2, which is also the launcher's third framebuffer,
     so it must be rebuilt on EVERY launch: cached, the hub's "now loading" card
     came back as background whenever an entity restored its rectangle. */
  sh_make_backdrop();
  sync_cache();
  barrier_();
}
static const sh_sprite_t* spr(int id) { return &SH_SPRITES[id]; }

static void restore(int x, int y, int w, int h) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > W) w = W - x;
  if (y + h > H) h = H - y;
  if (w <= 0 || h <= 0) return;
  cmd(2, BG_BASE + (uint32_t)y * W * 4u + (uint32_t)x * 4u,
      g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u,
      (uint32_t)w, (uint32_t)h, (uint32_t)W * 4u, 0, 0, 255);
}
static void sh_fill_rect(int x, int y, int w, int h, uint32_t c) {
  if (x < 0 || y < 0 || x + w > W || y + h > H) return;
  cmd(1, 0, g_back + (uint32_t)y * STRIDE + (uint32_t)x * 4u, (uint32_t)w, (uint32_t)h, 4, c, 0, 255);
}
static void sh_blit_sprite(int id, int x, int y) {
  const sh_sprite_t* s = spr(id);
  int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int x1 = x + s->w, y1 = y + s->h;
  if (x1 > W) x1 = W;
  if (y1 > H) y1 = H;
  if (x0 >= x1 || y0 >= y1) return;
  cmd(3, ATLAS + ((uint32_t)(s->y + y0 - y) * SH_ATLAS_W + (uint32_t)(x0 - x)) * 4u,
      g_back + (uint32_t)y0 * STRIDE + (uint32_t)x0 * 4u,
      (uint32_t)(x1 - x0), (uint32_t)(y1 - y0), SH_ATLAS_W * 4u, 0, 0, 255);
}
// erase where this entity was drawn in the current buffer, then draw it.
// The stored size is used for the erase, so a different sh_frame or a reused slot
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
  if (x + (int)s->w <= 0 || y + (int)s->h <= 0 || x >= W || y >= H) return;
  e->ox[b] = (int16_t)x; e->oy[b] = (int16_t)y;
  e->dw[b] = (uint8_t)s->w; e->dh[b] = (uint8_t)s->h;
  e->drawn[b] = 1;
  sh_blit_sprite(id, x, y);
}
static void ent_center(int id, ent_t* e) {
  const sh_sprite_t* s = spr(id);
  ent_draw(id, e, e->x - s->w / 2, e->y - s->h / 2);
}
// Entities that just died/left keep their drawn[] flags: erase them here, in
// whichever buffer they were last painted (each buffer is visited every other
// sh_frame, so two passes clean both).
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
  for (int i = 0; i < lives && i < 5; i++) sh_blit_sprite(S_PLAYER, W - 40 - i * 42 - 31, 18);
}

// ---------------------------------------------------------------- game
static uint32_t rnd_state = 20260912u;
static int rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return (int)((rnd_state >> 16) & 0x7fffu); }

static void init_stars(void) {
  for (int i = 0; i < SH_NSTARS; i++) {
    star_x[i] = (int16_t)(rnd() % W);
    star_y[i] = (int16_t)(rnd() % H);
    star_b[i] = (uint8_t)(rnd() % 3);
  }
}
static void erase_stars(void) {
  for (int i = 0; i < SH_NSTARS; i++) {
    int oy = (star_y[i] + H - 6) % H;
    restore(star_x[i], oy, 2, 2);
  }
}
static void draw_stars(void) {
  for (int i = 0; i < SH_NSTARS; i++) {
    int x = star_x[i], y = star_y[i];
    uint32_t col = star_b[i] == 2 ? 0xffffffffu : (star_b[i] == 1 ? 0xffc8c8ffu : 0xff8888c8u);
    sh_fill_rect(x, y, 2, 2, col);
    star_y[i] = (int16_t)(y + 3 >= H ? y + 3 - H : y + 3);
  }
}

static void add_boom(int x, int y) {
  for (int i = 0; i < SH_MAX_BOOM; i++) if (!booms[i].act) {
    booms[i].act = 1; booms[i].x = (int16_t)x; booms[i].y = (int16_t)y;
    booms[i].type = S_BOOM1; boom_f[i] = 0;   // keep drawn[]: erases the previous use
    return;
  }
}
static void spawn_enemy(void) {
  for (int i = 0; i < SH_MAX_ENEMY; i++) if (!enemies[i].act) {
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
  for (int i = 0; i < SH_MAX_MET; i++) if (!mets[i].act) {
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
  for (int i = 0; i < SH_MAX_PB && n < 2; i++) if (!pbul[i].act) {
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
  for (int i = 0; i < SH_MAX_ENEMY; i++) if (enemies[i].act) {
    int dx = enemies[i].x - playerX, dy = enemies[i].y - playerY;
    if (dx > -140 && dx < 140 && dy > -160 && dy < 160) { add_boom(enemies[i].x, enemies[i].y); enemies[i].act = 0; }
  }
  for (int i = 0; i < SH_MAX_MET; i++) if (mets[i].act) {
    int dx = mets[i].x - playerX, dy = mets[i].y - playerY;
    if (dx > -140 && dx < 140 && dy > -160 && dy < 160) { add_boom(mets[i].x, mets[i].y); mets[i].act = 0; }
  }
  for (int i = 0; i < SH_MAX_EB; i++) if (ebul[i].act) {
    int dx = ebul[i].x - playerX, dy = ebul[i].y - playerY;
    if (dx > -80 && dx < 80 && dy > -200 && dy < 80) ebul[i].act = 0;
  }
  playerX = W / 2;    // drawn[] is left intact so the old rect gets erased
}
static void sh_reset_game(void) {
  for (int i = 0; i < SH_MAX_ENEMY; i++) enemies[i].act = 0;
  for (int i = 0; i < SH_MAX_PB; i++) pbul[i].act = 0;
  for (int i = 0; i < SH_MAX_EB; i++) ebul[i].act = 0;
  for (int i = 0; i < SH_MAX_MET; i++) mets[i].act = 0;
  for (int i = 0; i < SH_MAX_BOOM; i++) booms[i].act = 0;
  playerX = W / 2; playerY = H - 46; lives = 3; sh_score = 0; wave = 1;
  spawn_cd = 40; invuln = 120; gameover = 0; fire_cd = 0;
  sh_frame = 0;
  sh_full[0] = sh_full[1] = 1;
}

static void update(void) {
  uint32_t k = (sh_in_left ? 1u : 0u) | (sh_in_right ? 2u : 0u) |
               (sh_in_fire ? 4u : 0u);
  sh_frame++;
  if (gameover) { if (sh_in_restart) sh_reset_game(); return; }

  /* The stick drives horizontal speed proportionally (Q8, -256..256); keys and
     the digital pad bits keep the original fixed 7 px/frame. */
  if (sh_ax) playerX += sh_ax * 7 / 256;
  else {
    if (k & 1u) playerX -= 7;
    if (k & 2u) playerX += 7;
  }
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

  for (int i = 0; i < SH_MAX_PB; i++) if (pbul[i].act) {
    pbul[i].y += pbul[i].vy;
    if (pbul[i].y < -30) { pbul[i].act = 0; continue; }
    for (int j = 0; j < SH_MAX_ENEMY; j++) if (enemies[j].act) {
      const sh_sprite_t* es = spr(enemies[j].type);
      if (overlap(pbul[i].x - 7, pbul[i].y - 12, 14, 24,
                  enemies[j].x - es->w / 2, enemies[j].y - es->h / 2, es->w, es->h)) {
        pbul[i].act = 0;
        if (--enemies[j].hp == 0) { add_boom(enemies[j].x, enemies[j].y); sh_score += 10; enemies[j].act = 0; }
        break;
      }
    }
    if (!pbul[i].act) continue;
    for (int j = 0; j < SH_MAX_MET; j++) if (mets[j].act) {
      const sh_sprite_t* ms = spr(mets[j].type);
      if (overlap(pbul[i].x - 7, pbul[i].y - 12, 14, 24,
                  mets[j].x - ms->w / 2, mets[j].y - ms->h / 2, ms->w, ms->h)) {
        pbul[i].act = 0;
        if (--mets[j].hp == 0) { add_boom(mets[j].x, mets[j].y); sh_score += 5; mets[j].act = 0; }
        break;
      }
    }
  }

  for (int i = 0; i < SH_MAX_ENEMY; i++) if (enemies[i].act) {
    if ((sh_frame + i * 13) % 100 == 0 && enemies[i].y > 0 && enemies[i].y < H - 120) {
      if (playerX > enemies[i].x + 20) enemies[i].vx = 2;
      else if (playerX < enemies[i].x - 20) enemies[i].vx = -2;
    }
    enemies[i].y += enemies[i].vy;
    enemies[i].x += enemies[i].vx;
    if (enemies[i].x < 48 || enemies[i].x > W - 48) enemies[i].vx = -enemies[i].vx;
    if (enemies[i].y > H + 90) { enemies[i].act = 0; continue; }
    if ((sh_frame + i * 7) % 80 == 0) {
      for (int b = 0; b < SH_MAX_EB; b++) if (!ebul[b].act) {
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

  for (int i = 0; i < SH_MAX_MET; i++) if (mets[i].act) {
    mets[i].y += mets[i].vy; mets[i].x += mets[i].vx;
    if (mets[i].x < 48 || mets[i].x > W - 48) mets[i].vx = -mets[i].vx;
    if (mets[i].y > H + 90) { mets[i].act = 0; continue; }
    const sh_sprite_t* ms = spr(mets[i].type);
    if (!invuln && overlap(playerX - 26, playerY - 24, 52, 48,
                           mets[i].x - ms->w / 2, mets[i].y - ms->h / 2, ms->w, ms->h)) {
      mets[i].act = 0; player_die();
    }
  }

  for (int i = 0; i < SH_MAX_EB; i++) if (ebul[i].act) {
    ebul[i].y += ebul[i].vy;
    if (ebul[i].y > H + 20) { ebul[i].act = 0; continue; }
    if (!invuln && overlap(playerX - 20, playerY - 18, 40, 36, ebul[i].x - 6, ebul[i].y - 8, 12, 16)) {
      ebul[i].act = 0; player_die();
    }
  }

  for (int i = 0; i < SH_MAX_BOOM; i++) if (booms[i].act) {
    if (++boom_f[i] >= 12) { booms[i].act = 0; continue; }
    booms[i].type = (uint8_t)(S_BOOM1 + (boom_f[i] / 3 > 3 ? 3 : boom_f[i] / 3));
  }
}

static void draw(void) {
  /* Restore every old rectangle before painting any new sprite. */
  erase_stars();
  for (int i = 0; i < SH_MAX_MET; i++) ent_cleanup(&mets[i]);
  for (int i = 0; i < SH_MAX_ENEMY; i++) ent_cleanup(&enemies[i]);
  for (int i = 0; i < SH_MAX_EB; i++) ent_cleanup(&ebul[i]);
  for (int i = 0; i < SH_MAX_PB; i++) ent_cleanup(&pbul[i]);
  for (int i = 0; i < SH_MAX_BOOM; i++) ent_cleanup(&booms[i]);
  ent_cleanup(&pl);
  if (sh_full[g_buf]) {
    cmd(2, BG_BASE, g_back, W, H, (uint32_t)W * 4u, 0, 0, 255);
    sh_full[g_buf] = 0;
  }
  draw_stars();
  for (int i = 0; i < SH_MAX_MET; i++) if (mets[i].act) ent_center(mets[i].type, &mets[i]);
  for (int i = 0; i < SH_MAX_ENEMY; i++) if (enemies[i].act) ent_center(enemies[i].type, &enemies[i]);
  for (int i = 0; i < SH_MAX_EB; i++) if (ebul[i].act) ent_center(S_EBULLET, &ebul[i]);
  if (!gameover && (invuln == 0 || (sh_frame & 4))) ent_draw(S_PLAYER, &pl, playerX - 31, playerY - 30);
  for (int i = 0; i < SH_MAX_PB; i++) if (pbul[i].act) ent_center(S_BULLET, &pbul[i]);
  for (int i = 0; i < SH_MAX_BOOM; i++) if (booms[i].act) ent_center(booms[i].type, &booms[i]);
  hud_text(16, 12, "SCORE"); hud_num(88, 12, sh_score, 6);
  hud_text(16, 26, "WAVE");  hud_num(88, 26, wave, 3);
  hud_lives();
  if (gameover) {
    hud_text(W / 2 - 72, H / 2 - 24, "GAME OVER");
    hud_text(W / 2 - 168, H / 2 + 8, "PRESS FIRE (F OR PAD-A) TO RESTART");
  }
}

void gc_run_shmup(uint32_t *fbin) {
  if (B(0) != 0x424c5431u || V(0) != 0x56494431u) fail(1);
  uint32_t t0 = tick_();
  while (!(B(4) & 8) || !(V(4) & 4))
    if ((uint32_t)(tick_() - t0) > 200000000u) fail(2);

  /* Two framebuffers only: the game presents through main's present(), which
     owns the flip mailbox and the present_active bookkeeping. Writing V(8)/V(12)
     by hand left that state stale, so the next present_wait() - returning to the
     launcher, or a JTAG hold - failed with FAIL=5. */
  sh_saved_triple = triple_buffer;
  blit_fence();
  present_wait();
  triple_buffer = 0;
  g_front = V(0x10) == FB0 ? FB1 : FB0;
  blit(OP_FILL, 0, g_front, W, H, 4u, STRIDE, 0xff05070fu, 0, 0);
  g_back = present(g_front);
  g_buf = g_back == FB1;
  sh_upload_assets();

  init_stars();
  sh_reset_game();
  gc_reset_input();
  gc_uart_report("play", "shmup");

  uint32_t sh_frames = 0;
  for (;;) {
    GcInput in = gc_poll();
    if (in.back) {
      blit_fence();
      present_wait();
      triple_buffer = sh_saved_triple;
      *fbin = g_back;
      gc_uart_report("exit", "shmup");
      return;
    }
    sh_in_left  = (in.pad & GC_LEFT)  ? 1u : 0u;
    sh_in_right = (in.pad & GC_RIGHT) ? 1u : 0u;
    sh_ax = in.ax;
    sh_in_fire  = (in.pad & (GC_A | GC_B)) ? 1u : 0u;
    sh_in_restart = (in.rise & (GC_A | GC_B)) != 0 || in.ch == 'r';
    if (in.ch == 'r') sh_reset_game();

    blit_batch_begin();
    update();

    /* The branch's ASCII HUD already covers sh_score/wave/lives. Add the common
       game-center exit hint in the same raster path, so it follows the same
       double buffer instead of being a CPU-written overlay. */
    draw();
    hud_text(W - 136, 12, "Q/START HUB");

    /* Finish the batch only after every command for this sh_frame is queued. */
    blit_batch_end();

    /* Blocking two-buffer flip through the driver: it fences the engine, waits
       for the previous flip and returns the buffer to draw into next. */
    uint32_t next = present(g_back);
    g_front = g_back;
    g_back = next;
    g_buf = g_back == FB1;
    sh_frames++;

    M(0) = 0x0dd00005u; M(4) = sh_frame; M(8) = sh_score; M(12) = lives; M(16) = wave;
    if (in.grab) {
      present_wait();
      sync_cache();
      barrier_();
      gc_capture(V(0x10));
    }
    if (in.hold) gc_hold_for_capture(g_back);
    if ((sh_frames % 120u) == 0u) {
      gc_uart_report("play", "shmup");
      report(" sh_frame=", sh_frame); report(" sh_x=", (uint32_t)playerX);
      report(" sh_lives=", (uint32_t)lives); report(" sh_over=", gameover);
      uint32_t bullets = 0;
      for (unsigned i = 0; i < SH_MAX_PB; i++) bullets += pbul[i].act != 0;
      report(" sh_bullets=", bullets);
    }
  }
}
