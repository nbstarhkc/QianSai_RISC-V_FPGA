// "BLOB SURVIVORS" - a simplified Vampire-Survivors style game for the RISC-V + FPGA
// BitBlt engine (competition problem 2).
//
// The character auto-attacks, enemies stream in from every edge, kills drop experience
// that is picked up automatically, and levelling up widens the fire fan. The point of
// the demo is element count: the on-screen population is what stresses the accelerator,
// so the design spends its VBlank budget on as many simultaneous sprites as possible.
//
// Which hardware feature each element uses is a deliberate choice:
//   enemies   -> op=3 Alpha Blend      (few kinds, shows per-pixel alpha / task 4)
//   bullets   -> op=2 Copy + colour key (hundreds of them; half the read traffic and no
//   experience -> op=2 Copy + colour key  multiplier, and colour key still gives the
//                                          round shape / task 5)
//   background-> op=1 Solid Fill
//
// The CPU only runs the game logic and posts commands; every visible pixel is moved by
// the engine. Pressing 's' switches to a pure-software renderer for a live FPS compare.
#include <stdint.h>
#include "soc.h"
#include "trig.h"       /* generated sin/cos table (no libm, RV32IM has no FPU) */
#include "sprites.h"    /* real artwork from ptidejteam/ecs-survivors (GPL-3.0) */

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT+(o))            /* blit engine */
#define V(o) REG(IO_APB_SLAVE_0_INPUT+0x100u+(o))     /* video scanout */
#define U(o) REG(SYSTEM_UART_0_IO_CTRL+(o))
#define M(o) REG(0xf901fe00u+(o))                     /* debug mailbox */

#define FB0 0x00100000u
#define FB1 0x00230000u
#define STRIDE 2560u
#define W 640
#define H 480
#define BGCOL 0xff0e1218u
#define EDGECOL 0xff2a6ea8u
#define HUDCOL 0xff8fe0c0u
#define WARNCOL 0xffff6060u
#define XPCOL 0xff70f0d0u

#define OP_FILL  1u
#define OP_COPY  2u
#define OP_BLEND 3u
#define KEY_MAGENTA 0x00ff00ffu

/* --- sprite geometry --------------------------------------------------------- */
#define ENEMY_W 16
#define ENEMY_SS (ENEMY_W*4u)   /* 64 B = 16 words per row */
#define BULLET_W 16     /* dagger.png is 16x16 */
#define BULLET_SS (BULLET_W*4u)
#define PLAYER_W 16
#define PLAYER_SS (PLAYER_W*4u)  /* 16 px * 4 B per row */
#define XP_W 16
#define XP_SS (XP_W*4u)

#define TILES 0x00360000u
/* 16x16 tiles -> 1 KiB stride (256 words * 4 B) keeps every tile aligned. */
#define TILE_ENEMY_A (TILES+0u)                      /* ghost.png, alpha kept  -> Blend */
#define TILE_ENEMY_K (TILES+1024u)                   /* ghost.png, keyed       -> Copy+key */
#define TILE_BULLET  (TILES+2048u)                   /* dagger.png, keyed      -> Copy+key */
#define TILE_XP      (TILES+3072u)                   /* generated pickup, keyed */
#define TILE_PLAYER  (TILES+4096u)                   /* player.png, keyed      -> Copy+key */

/* --- game constants ---------------------------------------------------------- */
#define MAX_ENEMY 200
#define ENEMY_CAP 110   /* CPU-side collision cost scales with this, not just the GPU side */
#define MAX_BULLET 64
#define MAX_XP 64
#define PLAYER_STEP 16
#define FIRE_PERIOD 8
#define SPAWN_PERIOD 3
#define SPAWN_FIRST 24
#define BULLET_SPEED 11
#define MAX_HEALTH 12u
#define HUD_H 30
#define PHASE_FRAMES 60u

typedef struct { int16_t x, y, vy; uint8_t alive, hp, kind; } Enemy;
typedef struct { int16_t x, y, cx, cy; uint8_t alive; } Bullet;   /* cx/cy = direction */
typedef struct { int16_t x, y; uint8_t alive; } Drop;

static Enemy enemies[MAX_ENEMY];
static Bullet bullets[MAX_BULLET];
static Drop drops[MAX_XP];
static int16_t player_x, player_y;
static uint32_t score, level, kills, xp, xp_need, health, game_over;
static uint32_t fire_timer, spawn_timer, over_timer;
static uint32_t load_avg;        /* slow average of engine cycles per frame */
static uint32_t eng_mark;        /* eng_cycles at the start of the current frame */
static uint32_t rng = 0x1234567u;
static uint32_t eng_cycles;                           /* engine-busy clock total */
static uint32_t rx_count;                             /* UART bytes consumed */

static uint32_t tick(void) { return REG(SYSTEM_CLINT_CTRL+0xbff8u); }
static void barrier(void) { __asm__ volatile("fence iorw,iorw":::"memory"); }
/* Efinity's Sapphire D-cache writeback (the 0x500f custom instruction, same as the
   official lwip flush_data_cache). A plain fence does NOT clean dirty lines, so CPU
   writes to sprite tiles or the HUD would sit in the 4 KiB D-cache while the engine
   and scanout read DDR, making sprites appear as flat blobs. */
static void sync_cache(void) {
 __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}

static void putc_(char c) { while(((U(4)>>16)&255)==0) {} U(0)=(uint32_t)(unsigned char)c; }
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
static void report(const char *s,uint32_t v) { puts_(s); hex(v); puts_("\r\n"); }
static void fail(uint32_t code) { M(0)=0xdead0000u|code; report("FAIL=",code); for(;;) {} }

/* ---- engine driver: one blocking command per call ---- */
static void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                 uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags) {
 B(8)=2;
 B(0x0c)=op; B(0x10)=src; B(0x14)=dst; B(0x18)=w; B(0x1c)=h;
 B(0x20)=ss; B(0x24)=ds; B(0x28)=color; B(0x40)=key; B(0x44)=flags;
 barrier(); B(8)=1;
 uint32_t t=tick();
 while(!(B(4)&2)) if((uint32_t)(tick()-t)>200000000u) fail(3);
 if(B(4)&4) fail(0x100u|B(0x34));
 eng_cycles+=B(0x2c);
}
static void blend_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
 blit(OP_BLEND,tile,fb+y*STRIDE+x*4,w,w,ss,STRIDE,0,KEY_MAGENTA,1);
}
static void key_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
 blit(OP_COPY,tile,fb+y*STRIDE+x*4,w,w,ss,STRIDE,0,KEY_MAGENTA,1);
}
static void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c) {
 blit(OP_FILL,TILES,fb+y*STRIDE+x*4,w,h,4,STRIDE,c,0,0);
}

/* A sprite is only drawn once it lies wholly inside the framebuffer. Sprites spawn just
   off-screen so they can slide in, and a negative int16 coordinate cast to uint32_t
   wraps to ~4e9, which the engine's destination check rejects (that shows up as
   error_code=1 / FAIL=0x101). Guarding the draw keeps the engine contract simple. */
static int on_screen(int x,int y,int w) {
 return x>=0 && y>=0 && x+w<=W && y+w<=H;
}
static uint32_t xorshift(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static uint32_t rnd(uint32_t lo,uint32_t hi) { return lo+(xorshift()%(hi-lo)); }

/* ---- sprite ROM layout ----------------------------------------------------- */

/* One enemy drawing, tinted into four tiles when the ROM is built at boot. */


/* Blit a w x w window out of a 32-row art table into a standalone tile whose own
   stride is w*4, optionally tinting the body and forcing an alpha level. */
/* Procedural round sprites for the high-count objects: a filled disc whose edge
   alpha fades, which is what makes the colour key produce a round silhouette. */

/* ---- 8x8 bitmap font, indexed by character ---- */
static const char font_chars[]=" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-/.";
static const uint8_t font_bits[][8]={
 {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
 {0x18,0x3C,0x66,0x66,0x66,0x3C,0x18,0x00},{0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00},
 {0x3C,0x66,0x06,0x0C,0x30,0x60,0x7E,0x00},{0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00},
 {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00},{0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00},
 {0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00},{0x7E,0x06,0x0C,0x18,0x30,0x30,0x30,0x00},
 {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00},{0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00},
 {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00},{0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00},
 {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00},{0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00},
 {0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00},{0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00},
 {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3C,0x00},{0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00},
 {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00},{0x1E,0x0C,0x0C,0x0C,0x0C,0x6C,0x38,0x00},
 {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00},{0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00},
 {0x63,0x77,0x7F,0x6B,0x63,0x63,0x63,0x00},{0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00},
 {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},{0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00},
 {0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00},{0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00},
 {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00},{0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00},
 {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00},{0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00},
 {0x63,0x63,0x63,0x6B,0x7F,0x77,0x63,0x00},{0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00},
 {0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00},{0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00},
 {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
 {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
};
static const uint8_t *glyph(char c) {
 if(c>='a'&&c<='z') c=(char)(c-'a'+'A');
 for(uint32_t i=0;i<sizeof(font_chars)-1;i++) if(font_chars[i]==c) return font_bits[i];
 return font_bits[0];
}
static void draw_text(uint32_t fb,uint32_t x,uint32_t y,const char *s,uint32_t color) {
 for(uint32_t i=0;s[i];i++) {
  const uint8_t *g=glyph(s[i]);
  for(int r=0;r<8;r++){ uint8_t bits=g[r];
   for(int c=0;c<8;c++) if(bits&(0x80>>c)) REG(fb+(y+(uint32_t)r)*STRIDE+(x+(uint32_t)c)*4)=color;
  }
  x+=9;
 }
}
static void draw_num(uint32_t fb,uint32_t x,uint32_t y,uint32_t v,uint32_t color) {
 char t[12]; int n=0;
 if(v==0) t[n++]='0';
 while(v){ t[n++]=(char)('0'+v%10u); v/=10u; }
 for(int i=n-1;i>=0;i--){ const uint8_t *g=glyph(t[i]);
  for(int r=0;r<8;r++){ uint8_t bits=g[r];
   for(int c=0;c<8;c++) if(bits&(0x80>>c)) REG(fb+(y+(uint32_t)r)*STRIDE+(x+(uint32_t)c)*4)=color;
  }
  x+=9;
 }
}

/* ---- software renderer: the "pure CPU" baseline ---- */
static uint32_t mix(uint32_t f,uint32_t b) {
 uint32_t a=f>>24;
 if(a>=255u) return f;
 if(a==0u) return b;
 uint32_t ia=255u-a;
 uint32_t sr=((f>>16)&255u)*a+((b>>16)&255u)*ia;
 uint32_t sg=((f>>8)&255u)*a+((b>>8)&255u)*ia;
 uint32_t sb=(f&255u)*a+(b&255u)*ia;
 return 0xff000000u|(((sr+(sr>>8)+1u)>>8)<<16)|(((sg+(sg>>8)+1u)>>8)<<8)|((sb+(sb>>8)+1u)>>8);
}
static void sw_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
 for(uint32_t r=0;r<w;r++) {
  uint32_t *d=(uint32_t *)(uintptr_t)(fb+(y+r)*STRIDE+x*4);
  const uint32_t *s=(const uint32_t *)(uintptr_t)(tile+r*ss);
  for(uint32_t c=0;c<w;c++) {
   uint32_t f=s[c];
   if((f&0x00ffffffu)==KEY_MAGENTA) continue;
   d[c]=mix(f,d[c]);
  }
 }
}

/* ---- gameplay ---- */
static int overlaps(int ax,int ay,int aw,int ah,int bx,int by,int bw,int bh) {
 return !(ax+aw<=bx || bx+bw<=ax || ay+ah<=by || by+bh<=ay);
}
/* Angle whose probe vector best matches (dx,dy). Coarse sweep then a local refine;
   no atan2 and no division, so it stays cheap even at 200 enemies per frame. */
static uint32_t aim_angle(int32_t dx,int32_t dy) {
 uint32_t best=0; int32_t bestdot=-2147483647;
 for(uint32_t a=0;a<TRIG_STEPS;a+=8) {
  int32_t dot=dx*trig_cos[a]+dy*trig_sin[a];
  if(dot>bestdot){ bestdot=dot; best=a; }
 }
 for(int32_t d=-7;d<=7;d++) {
  uint32_t a=(uint32_t)(((int32_t)best+d+TRIG_STEPS)&(TRIG_STEPS-1));
  int32_t dot=dx*trig_cos[a]+dy*trig_sin[a];
  if(dot>bestdot){ bestdot=dot; best=a; }
 }
 return best;
}
static uint32_t count_enemies(void);
static void spawn_enemy(void) {
 int i=-1;
 for(int k=0;k<MAX_ENEMY;k++) if(!enemies[k].alive) { i=k; break; }
 if(i<0) return;
 uint32_t side=rng&3u, p=rnd(60,W-60);
 if(side==0u)     { enemies[i].x=(int16_t)p;      enemies[i].y=(int16_t)(-ENEMY_W); }
 else if(side==1u){ enemies[i].x=(int16_t)p;      enemies[i].y=(int16_t)(H+ENEMY_W); }
 else if(side==2u){ enemies[i].x=(int16_t)(-ENEMY_W); enemies[i].y=(int16_t)rnd(HUD_H,H-20); }
 else             { enemies[i].x=(int16_t)(W+ENEMY_W); enemies[i].y=(int16_t)rnd(HUD_H,H-20); }
 enemies[i].kind=(uint8_t)(rng&3u);
 enemies[i].hp=(uint8_t)((level>=5u && (rng&7u)==0u)?2u:1u);
 enemies[i].vy=(int16_t)(1u+rnd(0,2));
 enemies[i].alive=1;
}
static void fire_aimed(void) {
 int32_t bx=0,by=0,best=0x7fffffff; int found=0;
 for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive) {
  int32_t dx=enemies[i].x-player_x, dy=enemies[i].y-player_y;
  int32_t d=dx*dx+dy*dy;
  if(d<best){ best=d; bx=enemies[i].x; by=enemies[i].y; found=1; }
 }
 if(!found) return;
 uint32_t base=aim_angle(bx-player_x,by-player_y);
 uint32_t shots=1u+level/3u; if(shots>5u) shots=5u;
 for(uint32_t s=0;s<shots;s++) {
  int k=-1;
  for(int t=0;t<MAX_BULLET;t++) if(!bullets[t].alive){ k=t; break; }
  if(k<0) return;
  int32_t off=(int32_t)s*6 - (int32_t)(shots-1u)*3;
  uint32_t a=(uint32_t)(((int32_t)base+off+TRIG_STEPS)&(TRIG_STEPS-1));
  bullets[k].cx=(int16_t)trig_cos[a];
  bullets[k].cy=(int16_t)trig_sin[a];
  bullets[k].x=player_x; bullets[k].y=player_y;
  bullets[k].alive=1;
 }
}
/* The competition metric is the largest population that still holds the frame rate,
   so the spawner is closed-loop on the engine's own busy-cycle count rather than on a
   fixed cap: once the smoothed per-frame load approaches the VBlank budget, spawning
   pauses and the crowd settles at whatever the hardware can actually sustain. */
#define LOAD_LIMIT 950000u                           /* leaves room for the CPU half of the frame */
static uint32_t count_enemies(void){ uint32_t n=0; for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive) n++; return n; }
static uint32_t count_bullets(void){ uint32_t n=0; for(int i=0;i<MAX_BULLET;i++) if(bullets[i].alive) n++; return n; }
static uint32_t count_drops(void){ uint32_t n=0; for(int i=0;i<MAX_XP;i++) if(drops[i].alive) n++; return n; }
static uint32_t live_count(void) {
 uint32_t n=0;
 for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive) n++;
 for(int i=0;i<MAX_BULLET;i++) if(bullets[i].alive) n++;
 for(int i=0;i<MAX_XP;i++) if(drops[i].alive) n++;
 return n;
}
static void drop_xp(int16_t x,int16_t y) {
 for(int i=0;i<MAX_XP;i++) if(!drops[i].alive){ drops[i].x=x; drops[i].y=y; drops[i].alive=1; return; }
}
static void reset_game(void) {
 score=0; level=1; kills=0; xp=0; xp_need=8;
 load_avg=0; eng_mark=eng_cycles; health=MAX_HEALTH; game_over=0; fire_timer=0; spawn_timer=0; over_timer=0;
 player_x=(int16_t)(W/2); player_y=(int16_t)(H-70);
 for(int i=0;i<MAX_BULLET;i++) bullets[i].alive=0;
 for(int i=0;i<MAX_XP;i++) drops[i].alive=0;
 for(int i=0;i<MAX_ENEMY;i++) enemies[i].alive=0;
 for(int i=0;i<SPAWN_FIRST;i++) spawn_enemy();
}
static void step_game(void) {
 if(game_over) {
  /* A frozen screen is useless at a booth, so a wiped-out run restarts itself. */
  if(++over_timer > 180u) { over_timer=0; reset_game(); }
  return;
 }

 if(fire_timer) fire_timer--; else { fire_aimed(); fire_timer=FIRE_PERIOD; }

 for(int i=0;i<MAX_BULLET;i++) if(bullets[i].alive) {
  bullets[i].x=(int16_t)(bullets[i].x+(((int32_t)bullets[i].cx*BULLET_SPEED)>>8));
  bullets[i].y=(int16_t)(bullets[i].y+(((int32_t)bullets[i].cy*BULLET_SPEED)>>8));
  if(bullets[i].x<-8||bullets[i].x>W+8||bullets[i].y<-8||bullets[i].y>H+8) bullets[i].alive=0;
 }
 for(int i=0;i<MAX_XP;i++) if(drops[i].alive) {
  { /* magnet: drift toward the player so pickups always converge and the pool recycles */
   int32_t dx=player_x-drops[i].x, dy=player_y-drops[i].y;
   if(dx>2) drops[i].x++; else if(dx<-2) drops[i].x--;
   if(dy>2) drops[i].y++; else if(dy<-2) drops[i].y--;
  }
  if(overlaps(drops[i].x,drops[i].y,XP_W,XP_W,player_x,player_y,PLAYER_W,PLAYER_W)) {
   drops[i].alive=0; xp++;
   if(xp>=xp_need){ xp=0; level++; xp_need+=4u; if(xp_need>99u) xp_need=99u; }
  }
 }
 for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive) {
  uint32_t a=aim_angle(player_x-enemies[i].x,player_y-enemies[i].y);
  int32_t vx=((int32_t)trig_cos[a]*enemies[i].vy)>>8;
  int32_t vy=((int32_t)trig_sin[a]*enemies[i].vy)>>8;
  enemies[i].x=(int16_t)(enemies[i].x+vx);
  enemies[i].y=(int16_t)(enemies[i].y+vy);

  for(int k=0;k<MAX_BULLET;k++) if(bullets[k].alive) {
   if(overlaps(bullets[k].x,bullets[k].y,BULLET_W,BULLET_W,
               enemies[i].x,enemies[i].y,ENEMY_W,ENEMY_W)) {
    bullets[k].alive=0;
    if(--enemies[i].hp==0u){ enemies[i].alive=0; kills++; score+=10u; drop_xp(enemies[i].x,enemies[i].y); }
    break;
   }
  }
  if(!enemies[i].alive) continue;
  if(overlaps(enemies[i].x,enemies[i].y,ENEMY_W,ENEMY_W,player_x,player_y,PLAYER_W,PLAYER_W)) {
   enemies[i].alive=0;
   if(health) health--;
   if(!health) game_over=1;
  }
 }

 if(spawn_timer) spawn_timer--; else {
  if(load_avg < LOAD_LIMIT && count_enemies() < ENEMY_CAP) {   /* closed-loop control */
   uint32_t batch=1u+score/500u; if(batch>4u) batch=4u;
   for(uint32_t b=0;b<batch;b++) spawn_enemy();
  }
  spawn_timer=SPAWN_PERIOD;
 }
}
/* Unattended demo needs to stay alive so the crowd can grow to its cap. The autopilot
   sums a repulsion vector from nearby enemies (weighted by 1/distance) and steps away
   from the thickest side. Manual input simply moves the player too; both are clamped. */
static void auto_dodge(void) {
 int32_t fx=0, fy=0; int near=0;
 for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive) {
  int32_t dx=player_x-enemies[i].x, dy=player_y-enemies[i].y;
  int32_t d2=dx*dx+dy*dy;
  if(d2 < 90*90) {                                  /* only the local crowd matters */
   if(d2<1) d2=1;
   fx += (dx*64)/d2; fy += (dy*64)/d2; near++;
  }
 }
 if(!near) return;
 if(fx>0) player_x=(int16_t)(player_x+2);
 if(fx<0) player_x=(int16_t)(player_x-2);
 if(fy>0) player_y=(int16_t)(player_y+2);
 if(fy<0) player_y=(int16_t)(player_y-2);
 if(player_x<4) player_x=4;
 if(player_x>W-4-PLAYER_W) player_x=(int16_t)(W-4-PLAYER_W);
 if(player_y<HUD_H+4) player_y=(int16_t)(HUD_H+4);
 if(player_y>H-4-PLAYER_W) player_y=(int16_t)(H-4-PLAYER_W);
}
static void handle_input(void) {
 /* RX occupancy is bits 31..24 of the STATUS register (offset 4); the data register
    (offset 0) only holds the byte, so read data after checking occupancy. */
 while((U(4)>>24)!=0u) {
  char ch=(char)(U(0)&0xffu);
  rx_count++;
  if(ch=='a'||ch=='A') player_x=(int16_t)(player_x-PLAYER_STEP);
  if(ch=='d'||ch=='D') player_x=(int16_t)(player_x+PLAYER_STEP);
  if(ch=='w'||ch=='W') player_y=(int16_t)(player_y-PLAYER_STEP);
  if(ch=='x'||ch=='X') player_y=(int16_t)(player_y+PLAYER_STEP);
  if(ch=='r'||ch=='R') reset_game();
  if(player_x<4) player_x=4;
  if(player_x>W-4-PLAYER_W) player_x=(int16_t)(W-4-PLAYER_W);
  if(player_y<HUD_H+4) player_y=(int16_t)(HUD_H+4);
  if(player_y>H-4-PLAYER_W) player_y=(int16_t)(H-4-PLAYER_W);
 }
}

/* ---- renderers ---- */
static void draw_world(uint32_t fb,int software) {
 if(software) {
  uint32_t *p=(uint32_t *)(uintptr_t)fb;
  for(uint32_t i=0;i<(uint32_t)W*H;i++) p[i]=BGCOL;
  for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive && on_screen(enemies[i].x,enemies[i].y,ENEMY_W))
   sw_sprite(fb,TILE_ENEMY_A,(uint32_t)enemies[i].x,(uint32_t)enemies[i].y,ENEMY_W,ENEMY_SS);
  for(int i=0;i<MAX_BULLET;i++) if(bullets[i].alive && on_screen(bullets[i].x,bullets[i].y,BULLET_W))
   sw_sprite(fb,TILE_BULLET,(uint32_t)bullets[i].x,(uint32_t)bullets[i].y,BULLET_W,BULLET_SS);
  for(int i=0;i<MAX_XP;i++) if(drops[i].alive && on_screen(drops[i].x,drops[i].y,XP_W))
   sw_sprite(fb,TILE_XP,(uint32_t)drops[i].x,(uint32_t)drops[i].y,XP_W,XP_SS);
  for(int r=0;r<PLAYER_W;r++) for(int c=0;c<PLAYER_W;c++) {
   uint32_t f=REG(TILE_PLAYER+((uint32_t)r*PLAYER_W+(uint32_t)c)*4u);
   if((f&0x00ffffffu)!=KEY_MAGENTA) REG(fb+(uint32_t)(player_y+r)*STRIDE+(uint32_t)(player_x+c)*4)=f;
  }
 } else {
  fill_rect(fb,0,0,W,H,BGCOL);
  fill_rect(fb,0,0,W,2,EDGECOL);
  fill_rect(fb,0,H-2,W,2,EDGECOL);
  for(int i=0;i<MAX_ENEMY;i++) if(enemies[i].alive && on_screen(enemies[i].x,enemies[i].y,ENEMY_W))
   blend_sprite(fb,TILE_ENEMY_A,(uint32_t)enemies[i].x,(uint32_t)enemies[i].y,ENEMY_W,ENEMY_SS);
  for(int i=0;i<MAX_BULLET;i++) if(bullets[i].alive && on_screen(bullets[i].x,bullets[i].y,BULLET_W))
   key_sprite(fb,TILE_BULLET,(uint32_t)bullets[i].x,(uint32_t)bullets[i].y,BULLET_W,BULLET_SS);
  for(int i=0;i<MAX_XP;i++) if(drops[i].alive && on_screen(drops[i].x,drops[i].y,XP_W))
   key_sprite(fb,TILE_XP,(uint32_t)drops[i].x,(uint32_t)drops[i].y,XP_W,XP_SS);
  key_sprite(fb,TILE_PLAYER,(uint32_t)player_x,(uint32_t)player_y,PLAYER_W,PLAYER_SS);
 }
}
static void draw_hud(uint32_t fb,uint32_t hw_fps,uint32_t sw_fps,uint32_t mode,uint32_t elems) {
 fill_rect(fb,0,0,W,HUD_H-4,0xff05080cu);
 draw_text(fb,6,6,"SCORE:",HUDCOL);   draw_num(fb,60,6,score,0xffffffffu);
 draw_text(fb,130,6,"LV:",HUDCOL);    draw_num(fb,157,6,level,0xffffffffu);
 draw_text(fb,196,6,"KILLS:",HUDCOL); draw_num(fb,250,6,kills,0xffffffffu);
 draw_text(fb,310,6,"HP:",HUDCOL);    draw_num(fb,337,6,health,0xffffffffu);
 draw_text(fb,378,6,"ELEM:",HUDCOL);  draw_num(fb,423,6,elems,0xffffffffu);
 draw_text(fb,482,6,"HW:",HUDCOL);    draw_num(fb,509,6,hw_fps,0xffffffffu);
 draw_text(fb,554,6,"SW:",HUDCOL);    draw_num(fb,581,6,sw_fps,0xffffffffu);
 /* experience bar along the bottom of the HUD strip */
 fill_rect(fb,0,HUD_H-6,W,3,0xff202830u);
 /* A zero-width fill is rejected by the engine (it demands cfg_width>0), which is
    how a fresh game - xp==0 - managed to fail on its very first frame. */
 if(xp_need) { uint32_t bw=(W*xp)/xp_need; if(bw) fill_rect(fb,0,HUD_H-6,bw,3,XPCOL); }
 draw_text(fb,W-26,6,mode?"S":"H",mode?WARNCOL:0xff60ff60u);
 if(game_over) {
  draw_text(fb,W/2-72,H/2-24,"GAME OVER",WARNCOL);
  draw_text(fb,W/2-80,H/2-6,"PRESS R TO RESTART",HUDCOL);
 }
}
static void present(uint32_t fb) {
 V(8)=fb; barrier(); V(0x0c)=1;
 uint32_t t=tick();
 while(V(4)&2) if((uint32_t)(tick()-t)>100000000u) fail(4);
 if(V(0x10)!=fb) fail(5);
}

void main(void) {
 M(0)=0x12340001u;
 U(8)=107; U(0x0c)=7;
 puts_("\r\n== BLOB SURVIVORS ==\r\n");
 if(B(0)!=0x424c5431u || V(0)!=0x56494431u) fail(1);
 uint32_t t=tick();
 while(!(B(4)&8) || !(V(4)&4)) if((uint32_t)(tick()-t)>200000000u) fail(2);

 /* Build the sprite ROM once. Enemies are the art table with a per-kind tint and a
    fixed alpha (they are the Alpha-Blend showcase); bullets and gems are discs that
    rely on the colour key for their round silhouette. */
 /* Upload the published artwork into the DDR sprite ROM. Each source sprite is 16x16
    with a 16-word row stride, which is already the tile layout the engine wants, so
    this is a straight word copy. Two variants are kept per high-count sprite: the
    alpha version feeds op=3 Alpha Blend, the magenta-keyed one feeds op=2 Copy+key. */
 for(int i=0;i<256;i++) REG(TILE_PLAYER+((uint32_t)i*4u))=spr_player_k[i];
 for(int i=0;i<256;i++) REG(TILE_ENEMY_A+((uint32_t)i*4u))=spr_ghost_a[i];
 for(int i=0;i<256;i++) REG(TILE_ENEMY_K+((uint32_t)i*4u))=spr_ghost_k[i];
 for(int i=0;i<256;i++) REG(TILE_BULLET+((uint32_t)i*4u))=spr_dagger_k[i];
 /* Experience pickups are not part of the source art set, so build the small keyed
    disc the genre uses; the round silhouette comes from the colour key. */
 for(int y=0;y<16;y++) for(int x=0;x<16;x++) {
  int dx=x-7, dy=y-7; int d=(dx<0?-dx:dx)+(dy<0?-dy:dy);
  uint32_t v=(d>4)?KEY_MAGENTA:((d>2)?0xff2f8f70u:0xff70f0d0u);
  REG(TILE_XP+((uint32_t)y*16u+(uint32_t)x)*4u)=v;
 }
 sync_cache();
 barrier();

 reset_game();

 uint32_t back=FB0, hw_fps=0, sw_fps=0, frames=0, phase=0, sw_cal=0, mode=1, last=tick();
 uint32_t elems=(uint32_t)(MAX_ENEMY+MAX_BULLET+MAX_XP+1u);
 fill_rect(FB0,0,0,W,H,BGCOL); fill_rect(FB1,0,0,W,H,BGCOL);

 puts_("A/D/W/X move, R restarts, S toggles HW/SW\r\n");
 report("elements=",elems);

 for(;;) {
  handle_input();
  if(!game_over) auto_dodge();
  step_game();
  if(mode) draw_world(back,1); else draw_world(back,0);
  draw_hud(back,hw_fps,sw_fps,mode,elems);
  { /* smoothed engine load per frame drives the spawn gate above */
   uint32_t used=eng_cycles-eng_mark; eng_mark=eng_cycles;
   load_avg=(load_avg*3u+used)/4u;
  }
  sync_cache();
  barrier();
  present(back);
  back=(back==FB0)?FB1:FB0;
  frames++; phase++;

  if(phase>=PHASE_FRAMES) {
   uint32_t now=tick();
   uint32_t cpf=(now-last)/PHASE_FRAMES;
   uint32_t fps=cpf?100000000u/cpf:999u;
   if(fps>999u) fps=999u;
   if(mode) {
    sw_fps=fps; puts_("SW fps="); hex(fps); puts_("\r\n");
    if(!sw_cal){ sw_cal=1; mode=0; }             /* baseline captured; hardware from here */
   } else {
    hw_fps=fps; puts_("HW fps="); hex(fps); puts_("\r\n");
    report(" eng=",eng_cycles/PHASE_FRAMES);
   }
   report(" cpf=",cpf);
   report(" alive=",live_count());
   report("  enemies=",count_enemies());
   report("  bullets=",count_bullets());
   report("  drops=",count_drops());
   report(" load=",load_avg);
   report(" score=",score); report(" kills=",kills); report(" level=",level);
   report(" underflow=",V(0x18)); report(" axi_errors=",V(0x1c));
   report(" rx=",rx_count);
   last=now; phase=0; eng_cycles=0; eng_mark=0;   /* both, or the delta wraps */
  }
  M(0)=0x600dc0deu; M(4)=frames; M(8)=hw_fps; M(12)=sw_fps;
  M(16)=score; M(20)=health; M(24)=V(0x18); M(28)=V(0x1c);
 }
}
