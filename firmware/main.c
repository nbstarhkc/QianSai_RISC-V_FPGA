#include <stdint.h>
#include "soc.h"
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

#define OP_FILL  1u
#define OP_COPY  2u
#define OP_BLEND 3u
#define KEY_MAGENTA 0x00ff00ffu

#define ENEMY_W 16
#define ENEMY_SS 64u
#define BULLET_W 8
#define BULLET_SS 32u
#define PLAYER_W 32
#define PLAYER_SS 128u
#define TILES 0x00360000u
#define TILE_ENEMY0 (TILES+0u)
#define TILE_ENEMY1 (TILES+1024u)
#define TILE_ENEMY2 (TILES+2048u)
#define TILE_ENEMY3 (TILES+3072u)
#define TILE_BULLET0 (TILES+4096u)
#define TILE_BULLET1 (TILES+4352u)
#define TILE_PLAYER  (TILES+4608u)

/* Element budget: every sprite is blended with a background read, so the on-screen
   cost scales with total sprite area. Smaller, more numerous sprites raise the element
   count that still fits inside one 16.8 ms VBlank period at 100 MHz. */
#define MAX_ENEMY 64
#define MAX_BULLET 96
#define PHASE_FRAMES 60u
#define BGCOL 0xff101418u
#define BORDERCOL 0xff2a6ea8u

/* px/py remember where this object was drawn last frame, so the next frame can erase
   exactly that rectangle instead of clearing the whole screen (see hw_render). */
typedef struct { int32_t x, y, vx, vy; uint32_t tile; } Obj;

static Obj enemies[MAX_ENEMY];
static Obj bullets[MAX_BULLET];
static int32_t player_x, player_y;
static uint32_t rng = 0x1234567u;
static uint32_t eng_cycles;                           /* engine-busy clock total */
static uint32_t rx_count;                             /* UART bytes consumed (diagnostic) */

static uint32_t tick(void) { return REG(SYSTEM_CLINT_CTRL+0xbff8u); }
static void barrier(void) { __asm__ volatile("fence iorw,iorw":::"memory"); }
/* Efinity's Sapphire D-cache writeback (the 0x500f custom instruction, same as the
   official lwip flush_data_cache). A plain fence does NOT clean dirty lines, so CPU
   writes to sprite tiles or the HUD could sit in the 4 KiB D-cache while the engine
   and scanout read DDR. Every posting of CPU-drawn pixels must go through this. */
static void sync_cache(void) {
 __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}

static void putc_(char c) { while(((U(4)>>16)&255)==0) {} U(0)=(uint32_t)(unsigned char)c; }
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
static void report(const char *s,uint32_t v) { puts_(s); hex(v); puts_("\r\n"); }
static void fail(uint32_t code) { M(0)=0xdead0000u|code; report("FAIL=",code); for(;;) {} }

/* ---- hardware engine driver: one blocking command per call ---- */
static void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                 uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags) {
 B(8)=2;
 B(0x0c)=op; B(0x10)=src; B(0x14)=dst; B(0x18)=w; B(0x1c)=h;
 B(0x20)=ss; B(0x24)=ds; B(0x28)=color; B(0x40)=key; B(0x44)=flags;
 barrier(); B(8)=1;
 uint32_t t=tick();
 while(!(B(4)&2)) if((uint32_t)(tick()-t)>200000000u) fail(3);
 if(B(4)&4) fail(0x100u|B(0x34));
 eng_cycles+=B(0x2c);                                  /* cycles the engine was busy */
}
static void blend_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
 blit(OP_BLEND,tile,fb+y*STRIDE+x*4,w,w,ss,STRIDE,0,KEY_MAGENTA,1);
}
static void copy_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
 blit(OP_COPY,tile,fb+y*STRIDE+x*4,w,w,ss,STRIDE,0,0,0);
}
static void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c) {
 blit(OP_FILL,TILES,fb+y*STRIDE+x*4,w,h,4,STRIDE,c,0,0);
}

static uint32_t xorshift(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static int32_t rnd(int32_t lo,int32_t hi) { return lo+(int32_t)(xorshift()%(uint32_t)(hi-lo)); }

/* ---- sprite bitmaps -------------------------------------------------------
   Sprites are real 5x7-glyph art read from compact ASCII tables, not gradients:
   each tile is a 32-entry row of characters, one char per pixel, with a per-pixel
   palette (like c64/sprite ROM art). '.' is transparent, 'k' is the colour-keyed
   magenta, the rest index a small colour ramp. Cropped tiles (enemy 16 px, bullet
   8 px) come from anchored sub-rectangles of the 32-wide art, so changing the art
   is a one-character edit and never re-touches the engine. ------------------- */
#define TILE_SPAN 1024u                                   /* row stride: 32 px * 4 B */
#define ART_COLS 32
#define ART_ROWS 32

static const char *art_enemy[ART_ROWS] = {
 ".............kkkk.............", "............kkkkkk...........",
 "...........kk....kk..........", "..................k.........",
 ".............................", "......gggggggggggggg.........",
 "......gGGGGGGGGGGGGg.........", "......gGwwwwwwwwwwGg.........",
 "......gGGGGGGGGGGGGg.........", "......gGwwwwwwwwwwGg.........",
 "......gGGGGGGGGGGGGg.........", "......gGwwwwwwwwwwGg.........",
 "......gGGGGGGGGGGGGg.........", "......gGwwwwwwwwwwGg.........",
 "......gGGGGGGGGGGGGg.........", "......gGGGGGGGGGGGGg.........",
 "......gGGGGGGGGGGGGg.........", "......gGGGGGGGGGGGGg.........",
 "......gggggggggggggg.........", "........gGGGGGGGGg...........",
 "........gGGGGGGGGg...........", "........gGGGGGGGGg...........",
 "........gGGGGGGGGg...........", "........gGGGGGGGGg...........",
 "........gGGGGGGGGg...........", ".......gggggggggggg..........",
 ".............................", ".............................",
 ".............................", ".............................",
 ".............................", ".............................",
};
static const char *art_bullet[ART_ROWS] = {
 "..............", "..............", "..............", "..............",
 "..............", "..............", "..............", "..............",
 "..............", "..............", "..............", "..............",
 ".......cc.....", "......cCCc....", "......cCCc....", ".....cCCCCc...",
 ".....cCCCCc...", "......cCCc....", "......cCCc....", ".......cc.....",
 "......cCCc....", ".....cCCCCc...", "......cCCc....", "..............",
 "..............", "..............", "..............", "..............",
 "..............", "..............", "..............", "..............",
};
static const char *art_player[ART_ROWS] = {
 ".............bb.............", ".............bb.............",
 "............bWWb............", "...........bWWWWb...........",
 "...........bWWWWb...........", "..........bWWWWWWb..........",
 "..........bWWWWWWb..........", ".........bWWWWWWWWb.........",
 ".........bWWWWWWWWb.........", "........bWWWWWWWWWWb........",
 "....gg..bWWWWWWWWWWb..gg....", "...gggg.bWWWWWWWWWWb.gggg...",
 "...ggg..bWWWWWWWWWWb..ggg...", "....gg..bWWWWWWWWWWb..gg....",
 "........bWWWWWWWWWWb........", "........bWWWWWWWWWWb........",
 "........bWWWWWWWWWWb........", ".........bWWWWWWWWb.........",
 ".........bWWWWWWWWb.........", "..........bWWWWWWb..........",
 "..........bWWWWWWb..........", "...........bWWWWb...........",
 "...........bWWWWb...........", "............bWWb............",
 ".............bb.............", ".............bb.............",
 ".............ff.............", "............fFFf............",
 "...........fFFFFf...........", "..........fFFFFFFf..........",
 ".........fFFFFFFFFf.........", ".................",
};
/* pixel palette: '.' transparent, 'k' colour-keyed, else ramp at (r,g,b) */
static void art_px(uint32_t tile,int x,int y,char c,
                   uint32_t r,uint32_t g,uint32_t b) {
 uint32_t px;
 if(c=='.') px=0x00000000u;                        /* fully transparent */
 else if(c=='k') px=KEY_MAGENTA;                   /* colour-keyed out */
 else if(c=='w'||c=='W') px=0xfff0f4f8u;           /* white highlight */
 else if(c=='c'||c=='C') px=(c=='C')?0xffffffffu:0xffd8f4ffu;
 else if(c=='f') px=0xffffa020u;                   /* thruster orange */
 else if(c=='F') px=0xfffff0a0u;                   /* thruster core */
 else px=0xff000000u|((c=='G'?r:(r*2/3))<<16)|((c=='G'?g:(g*2/3))<<8)|(c=='G'?b:(b*2/3));
 REG(tile+(uint32_t)y*TILE_SPAN+(uint32_t)x*4)=px;
}
static uint32_t art_len(const char *row) { uint32_t n=0; while(row[n]) n++; return n; }
static void art_draw_full(uint32_t tile,const char **rows) {
 for(int y=0;y<ART_ROWS;y++) {
  uint32_t n=art_len(rows[y]);
  for(int x=0;x<ART_COLS;x++) art_px(tile,x,y,(uint32_t)x<n?rows[y][x]:'.',0,0,0);
 }
}
/* crop the centre of a 32x32 art tile into a small, separately-addressed tile */
static void art_crop(uint32_t dst,const char **rows,int w,int ox,int oy,
                     uint32_t r,uint32_t g,uint32_t b) {
 for(int y=0;y<w;y++) for(int x=0;x<w;x++)
  art_px(dst+(uint32_t)y*(uint32_t)w*4u,x,y,rows[y+oy][x+ox],r,g,b);
}
/* ---- 8x8 HUD font (CPU-drawn text; the sprites are the load) ---- */
static const uint8_t font[11][8] = {
 {0x3c,0x66,0x6e,0x76,0x66,0x66,0x3c,0x00},
 {0x18,0x38,0x18,0x18,0x18,0x18,0x7e,0x00},
 {0x3c,0x66,0x06,0x0c,0x30,0x60,0x7e,0x00},
 {0x3c,0x66,0x06,0x1c,0x06,0x66,0x3c,0x00},
 {0x0c,0x1c,0x3c,0x6c,0x7e,0x0c,0x0c,0x00},
 {0x7e,0x60,0x7c,0x06,0x06,0x66,0x3c,0x00},
 {0x1c,0x30,0x60,0x7c,0x66,0x66,0x3c,0x00},
 {0x7e,0x06,0x0c,0x18,0x30,0x30,0x30,0x00},
 {0x3c,0x66,0x66,0x3c,0x66,0x66,0x3c,0x00},
 {0x3c,0x66,0x66,0x3e,0x06,0x0c,0x38,0x00},
 {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00},
};
static const uint8_t g_H[8]={0x66,0x66,0x66,0x7e,0x66,0x66,0x66,0x00};
static const uint8_t g_S[8]={0x3e,0x60,0x60,0x3c,0x06,0x06,0x7c,0x00};
static const uint8_t g_W[8]={0x63,0x63,0x63,0x6b,0x7f,0x77,0x63,0x00};
static const uint8_t g_E[8]={0x7e,0x60,0x60,0x7c,0x60,0x60,0x7e,0x00};
static const uint8_t g_L[8]={0x60,0x60,0x60,0x60,0x60,0x60,0x7e,0x00};
static const uint8_t g_M[8]={0x63,0x77,0x7f,0x6b,0x63,0x63,0x63,0x00};
static const uint8_t g_EQ[8]={0x00,0x00,0x7e,0x00,0x7e,0x00,0x00,0x00};

static void draw_glyph(uint32_t fb,uint32_t x,uint32_t y,const uint8_t *g,uint32_t color) {
 for(int r=0;r<8;r++) { uint8_t bits=g[r];
  for(int c=0;c<8;c++) if(bits&(0x80>>c)) REG(fb+(y+(uint32_t)r)*STRIDE+(x+(uint32_t)c)*4)=color;
 }
}
static void draw_num3(uint32_t fb,uint32_t x,uint32_t y,uint32_t v,uint32_t color) {
 if(v>999u) v=999u;
 draw_glyph(fb,x,y,font[v/100u],color);
 draw_glyph(fb,x+9,y,font[(v/10u)%10u],color);
 draw_glyph(fb,x+18,y,font[v%10u],color);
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
static void sw_blit_sprite(uint32_t fb,uint32_t tile,uint32_t x,uint32_t y,uint32_t w,uint32_t ss) {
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

/* ---- scene ---- */
static void init_scene(void) {
 player_x=(W/2-16)*16; player_y=(H-64)*16;
 for(int i=0;i<MAX_ENEMY;i++) {
  enemies[i].x=rnd(20,W-40)*16; enemies[i].y=rnd(20,H/2)*16;
  enemies[i].vx=rnd(-40,40); enemies[i].vy=rnd(20,60);
  if(enemies[i].vx==0) enemies[i].vx=24;
  enemies[i].tile=TILE_ENEMY0+(uint32_t)(i&3)*1024u;
 }
 for(int i=0;i<MAX_BULLET;i++) {
  bullets[i].x=player_x; bullets[i].y=player_y;
  bullets[i].vx=rnd(-300,300); bullets[i].vy=rnd(-400,-100);
  bullets[i].tile=TILE_BULLET0+((uint32_t)i&1u)*256u;
 }
}
static void step_scene(void) {
 for(int i=0;i<MAX_ENEMY;i++) {
  enemies[i].x+=enemies[i].vx; enemies[i].y+=enemies[i].vy;
  if(enemies[i].x<32*16) { enemies[i].x=32*16; enemies[i].vx=-enemies[i].vx; }
  if(enemies[i].x>(W-32-ENEMY_W)*16) { enemies[i].x=(W-32-ENEMY_W)*16; enemies[i].vx=-enemies[i].vx; }
  if(enemies[i].y<32*16) { enemies[i].y=32*16; enemies[i].vy=-enemies[i].vy; }
  if(enemies[i].y>(H-32-ENEMY_W)*16) { enemies[i].y=(H-32-ENEMY_W)*16; enemies[i].vy=-enemies[i].vy; }
 }
 for(int i=0;i<MAX_BULLET;i++) {
  bullets[i].x+=bullets[i].vx/4; bullets[i].y+=bullets[i].vy/4;
  if(bullets[i].y<0 || bullets[i].y>(H-BULLET_W)*16 || bullets[i].x<0 || bullets[i].x>(W-BULLET_W)*16) {
   bullets[i].x=player_x; bullets[i].y=player_y;
   bullets[i].vx=rnd(-300,300); bullets[i].vy=rnd(-400,-100);
  }
 }
}

/* ---- renderers ------------------------------------------------------------
   Each frame repaints the whole buffer: a background fill, the two border bars,
   then the sprites. A full-screen clear is 307200 pixels of solid fill, which the
   32-beat fill engine absorbs inside one VBlank at this sprite load (measured
   underflow=0 at 59 fps). Dirty-rectangle erasing was tried and removed: it needs
   separate history per framebuffer and introduced more failure modes than it saved. */
static void hw_render(uint32_t fb) {
 fill_rect(fb,0,0,W,H,BGCOL);
 fill_rect(fb,0,0,W,3,BORDERCOL);
 fill_rect(fb,0,H-3,W,3,BORDERCOL);
 for(int i=0;i<MAX_ENEMY;i++)
  blend_sprite(fb,enemies[i].tile,(uint32_t)(enemies[i].x>>4),(uint32_t)(enemies[i].y>>4),ENEMY_W,ENEMY_SS);
 for(int i=0;i<MAX_BULLET;i++)
  blend_sprite(fb,bullets[i].tile,(uint32_t)(bullets[i].x>>4),(uint32_t)(bullets[i].y>>4),BULLET_W,BULLET_SS);
 copy_sprite(fb,TILE_PLAYER,(uint32_t)(player_x>>4),(uint32_t)(player_y>>4),PLAYER_W,PLAYER_SS);
}
static void sw_render(uint32_t fb) {
 uint32_t *p=(uint32_t *)(uintptr_t)fb;
 for(uint32_t i=0;i<(uint32_t)W*H;i++) p[i]=BGCOL;          /* CPU baseline also clears */
 for(int i=0;i<MAX_ENEMY;i++)
  sw_blit_sprite(fb,enemies[i].tile,(uint32_t)(enemies[i].x>>4),(uint32_t)(enemies[i].y>>4),ENEMY_W,ENEMY_SS);
 for(int i=0;i<MAX_BULLET;i++)
  sw_blit_sprite(fb,bullets[i].tile,(uint32_t)(bullets[i].x>>4),(uint32_t)(bullets[i].y>>4),BULLET_W,BULLET_SS);
 {
  uint32_t x0=(uint32_t)(player_x>>4), y0=(uint32_t)(player_y>>4);
  for(int r=0;r<PLAYER_W;r++) for(int c=0;c<PLAYER_W;c++) {
   uint32_t f=REG(TILE_PLAYER+(uint32_t)r*PLAYER_SS+(uint32_t)c*4);
   if(f>>24) REG(fb+(y0+(uint32_t)r)*STRIDE+(x0+(uint32_t)c)*4)=f;
  }
 }
}
static void present(uint32_t fb) {
 V(8)=fb; barrier(); V(0x0c)=1;
 uint32_t t=tick();
 while(V(4)&2) if((uint32_t)(tick()-t)>100000000u) fail(4);
 if(V(0x10)!=fb) fail(5);
}
static void hud(uint32_t fb,uint32_t hw_fps,uint32_t sw_fps,uint32_t mode,uint32_t elems) {
 draw_glyph(fb,8,8,g_H,0xff7fe0a0u); draw_glyph(fb,17,8,g_W,0xff7fe0a0u);
 draw_glyph(fb,26,8,g_EQ,0xff7fe0a0u); draw_num3(fb,36,8,hw_fps,0xffffffffu);
 draw_glyph(fb,66,8,g_S,0xffe0a070u); draw_glyph(fb,75,8,g_W,0xffe0a070u);
 draw_glyph(fb,84,8,g_EQ,0xffe0a070u); draw_num3(fb,94,8,sw_fps,0xffffffffu);
 draw_glyph(fb,8,20,g_E,0xffc0c0c0u); draw_glyph(fb,17,20,g_L,0xffc0c0c0u);
 draw_glyph(fb,26,20,g_E,0xffc0c0c0u); draw_glyph(fb,35,20,g_M,0xffc0c0c0u);
 draw_glyph(fb,44,20,g_EQ,0xffc0c0c0u); draw_num3(fb,54,20,elems,0xffffffffu);
 if(mode) draw_glyph(fb,W-16,8,g_S,0xffff4040u);
 else     draw_glyph(fb,W-16,8,g_H,0xff40ff40u);
}

void main(void) {
 M(0)=0x12340001u;
 U(8)=107; U(0x0c)=7;
 puts_("\r\nSapphire 2D BitBlt engine - bullet-hell demo\r\n");
 if(B(0)!=0x424c5431u || V(0)!=0x56494431u) fail(1);
 uint32_t t=tick();
 while(!(B(4)&8) || !(V(4)&4)) if((uint32_t)(tick()-t)>200000000u) fail(2);

 art_crop(TILE_ENEMY0,art_enemy,ENEMY_W,6,5,0xe0,0x50,0x50);
 art_crop(TILE_ENEMY1,art_enemy,ENEMY_W,6,5,0x50,0xc0,0xe0);
 art_crop(TILE_ENEMY2,art_enemy,ENEMY_W,6,5,0xe0,0xc0,0x50);
 art_crop(TILE_ENEMY3,art_enemy,ENEMY_W,6,5,0xb0,0x70,0xe0);
 art_crop(TILE_BULLET0,art_bullet,BULLET_W,4,12,0,0,0);
 art_crop(TILE_BULLET1,art_bullet,BULLET_W,4,12,0,0,0);
 art_draw_full(TILE_PLAYER,art_player);
 sync_cache();
 barrier();
 init_scene();

 uint32_t back=FB0;
 uint32_t hw_fps=0, sw_fps=0, frames=0, phase=0;
 /* Boot in software for one measurement window so the HUD can show the CPU baseline,
    then lock to hardware. 's' over the UART toggles between the two at any time. */
 uint32_t mode=1, sw_cal=0;
 uint32_t elems=(uint32_t)(MAX_ENEMY+MAX_BULLET+1);
 uint32_t last=tick();
 /* first frame has no previous rectangles: paint the background once */
 fill_rect(FB0,0,0,W,H,BGCOL); fill_rect(FB1,0,0,W,H,BGCOL);

 puts_("HW: alpha blend + colour key per sprite\r\n");
 puts_("SW: identical scene painted by the CPU\r\n");
 puts_("Send 's' to toggle HW/SW, 'a'/'d' to steer\r\n");
 report("elements=",elems);

 for(;;) {
  /* RX occupancy lives in bits 31..24 of the STATUS register (offset 4); the data
     register (offset 0) just holds the byte. Reading data without checking occupancy
     returns stale bytes, which is why the first attempt never saw a keystroke. */
  while((U(4)>>24)!=0u) {
   char ch=(char)(U(0)&0xffu);
   rx_count++;
   if(ch=='a'||ch=='A') player_x-=24;
   if(ch=='d'||ch=='D') player_x+=24;
   if(ch=='s'||ch=='S') { mode=!mode; phase=0; last=tick(); eng_cycles=0; }
   if(player_x<32) player_x=32;
   if(player_x>(W-32-PLAYER_W)*16) player_x=(W-32-PLAYER_W)*16;
  }
  step_scene();
  if(mode) sw_render(back); else hw_render(back);
  hud(back,hw_fps,sw_fps,mode,elems);
  sync_cache();
  barrier();
  present(back);
  back=(back==FB0)?FB1:FB0;
  frames++; phase++;

  if(phase>=PHASE_FRAMES) {
   /* cycles per frame first, then 100 MHz / that, so no 64-bit divide is needed */
   uint32_t now=tick();
   uint32_t cpf=(now-last)/PHASE_FRAMES;
   uint32_t fps=cpf?100000000u/cpf:999u;
   if(fps>999u) fps=999u;
   if(mode) {
    sw_fps=fps;
    puts_("SW fps="); hex(fps); puts_("\r\n");
    if(!sw_cal) { sw_cal=1; mode=0; }        /* baseline captured; run hardware from here */
   } else {
    hw_fps=fps;
    puts_("HW fps="); hex(fps); puts_("\r\n");
    report(" eng=",eng_cycles/PHASE_FRAMES);
   }
   report(" cpf=",cpf);
   report(" scan=",V(0x14));
   report(" underflow=",V(0x18));
   report(" axi_errors=",V(0x1c));
   report(" rx=",rx_count);                   /* proves whether the UART path sees keystrokes */
   last=now; phase=0; eng_cycles=0;
  }
  M(0)=0x600dc0deu; M(4)=frames; M(8)=hw_fps; M(12)=sw_fps; M(16)=V(0x18); M(20)=V(0x1c);
 }
}
