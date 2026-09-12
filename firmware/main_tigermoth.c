// Native Tigermoth game layer on the Ti60 board.
//
// game/maths.c, game/bullets.c, game/stage_play_patterns.c and
// game/stage_play_leveldata.c are the ORIGINAL pmprog/TigermothGBA sources
// (MIT) compiled unmodified. This file only provides the HAL:
//   - SetPixel records dots (bullets); the frame flush turns them into commands
//   - an OAM array in DDR that the game writes with the usual attr0/attr1/attr2
//     idiom; a render pass decodes it and blits 32x32 sprites from a tile atlas
//   - the play field is cleared with one Fill, the player is one alpha blit
// The RISC-V core never writes a pixel.
//
// NOTE ON ART: the level data references sprite tiles 516/532/548/564/580 (596
// tiles total) but the public repository ships only a 148-tile tigermoth.bin,
// so the published sprite art is a placeholder that does not match its own
// level data. The atlas below is therefore generated placeholder art; drop in
// a real 32x32 sprite sheet to change the look without touching this code.
#include <stdint.h>
#include "soc.h"

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT+(o))
#define V(o) REG(IO_APB_SLAVE_0_INPUT+0x100u+(o))
#define M(o) REG(0xf9000e00u+(o))
#define GPIO_IN REG(SYSTEM_GPIO_0_IO_CTRL)

#define FB0 0x00100000u
#define FB1 0x00230000u
#define PLAYER 0x00360000u
#define DOT    0x00364000u
#define OAM_SPRITES 5
// Sprite atlas embedded from the repository's own GBA sheet by build_app.ps1
// (tools/make_atlas.py converts it to ARGB8888 on the PC, objcopy embeds it):
// 5 sprites * 4096 B followed by their horizontally flipped copies. Swapping in
// a different sheet only changes the atlas file, not this code.
extern const unsigned char _binary_atlas_bin_start[];
#define ATLAS  ((uint32_t)(uintptr_t)_binary_atlas_bin_start)
#define ATLASF (ATLAS + (uint32_t)OAM_SPRITES*4096u)
#define STRIDE 2560u

#include "gba.h"
#include "maths.h"
#include "bullets.h"
#include "vars.h"
#include "stage_play.h"

ranctx randomsource;
int frame_delay = 0;
int frame_time = 0;
unsigned char stage_initialised = 0;
u8 player_dead = 0;
u8 player_x = 120;
u8 player_y = 140;

#define FX 176
#define FY 80
#define FIELD_X 156
#define FIELD_Y 64
#define FIELD_W 328
#define FIELD_H 344
#define FIELD 0xff101820u
#define BG    0xff05070a
#define CAP   0xfff5ca45u

#define OAM_FIRST_TILE 516

static const u8 pal8[16][3] = {
    {0,0,0},{255,255,255},{104,55,43},{112,164,178},{111,61,134},{88,141,67},
    {53,40,121},{184,199,111},{111,79,37},{67,57,0},{154,103,89},{68,68,68},
    {108,108,108},{154,210,132},{108,94,181},{149,149,149}};

static uint32_t tick(void) { return REG(SYSTEM_CLINT_CTRL + 0xbff8u); }
static void putc_(char c) { while(((REG(SYSTEM_UART_0_IO_CTRL+4)>>16)&255)==0){} REG(SYSTEM_UART_0_IO_CTRL)=(uint32_t)c; }
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
static void report(const char *s, uint32_t v) { puts_(s); hex(v); puts_("\r\n"); }
static void barrier(void) { __asm__ volatile("fence iorw,iorw" ::: "memory"); }

static void cmd(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                uint32_t ss,uint32_t color,uint32_t key,uint32_t alpha) {
  B(8)=2; B(12)=op; B(16)=src; B(20)=dst; B(24)=w; B(28)=h;
  B(32)=ss; B(36)=STRIDE; B(40)=color; B(64)=key; B(68)=alpha; barrier(); B(8)=1;
  uint32_t t=tick();
  while(!(B(4)&2)) if((uint32_t)(tick()-t)>200000000u) { puts_("CMD TIMEOUT\r\n"); for(;;){} }
  if(B(4)&4) { puts_("CMD ERR\r\n"); for(;;){} }
}
static void fill(uint32_t fb,int x,int y,int w,int h,uint32_t c) {
  cmd(1,PLAYER,fb+(uint32_t)y*STRIDE+(uint32_t)x*4,(uint32_t)w,(uint32_t)h,4,c,0,255);
}
static void present(uint32_t fb) {
  V(8)=fb; barrier(); V(12)=1;
  uint32_t t=tick();
  while(V(4)&2) if((uint32_t)(tick()-t)>100000000u) { puts_("PRESENT TIMEOUT\r\n"); for(;;){} }
}
static uint32_t keys(void) { return (~GPIO_IN)&7u; }

#define DQMAX 1024
static u16 dqx[DQMAX], dqy[DQMAX];
static u8 dqc[DQMAX];
static int dqn;

void SetPixel(int X, int Y, u8 Colour) {
  if(Colour == 0) return;              // the per-frame field Fill does the erase
  if(X < 0 || X >= SCREEN_WIDTH || Y < 0 || Y >= SCREEN_HEIGHT) return;
  if(dqn < DQMAX) { dqx[dqn]=(u16)X; dqy[dqn]=(u16)Y; dqc[dqn]=Colour; dqn++; }
}

void *memcpy(void *d, const void *s, unsigned n) {
  u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
  while(n--) *a++ = *b++;
  return d;
}

void ProcessSpread(int X, int Y, const ShotSpread* Spread) {
  for(int i = Spread->StartAngle; i <= Spread->EndAngle; i += Spread->Spread)
    SpawnBullet(X, Y, i, Spread->Velocity, Spread->Colour, 2, Spread->BulletUpdate);
}

bool Bullet_TigermothStandard(int BulletIndex) {
  int bx = bullets[BulletIndex].x >> 8;
  int by = bullets[BulletIndex].y >> 8;
  if(bx >= player_x - 1 && bx <= player_x + 2 && by >= player_y - 1 && by <= player_y + 2) {
    player_dead = 1;
    return false;
  }
  return true;
}

static u32 quant(u32 v) { u32 c = (v >> 3) & 31u; return (c << 3) | (c >> 2); }

static const u32 sprite_col[OAM_SPRITES] = {
    0xffb8c76fu, 0xff9ad284u, 0xff6c5eb5u, 0xff9a6759u, 0xff40a4efu};

static void init_art(void) {
  volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)PLAYER;
  for(uint32_t y=0;y<32;y++) for(uint32_t x=0;x<32;x++) {
    uint32_t edge = (x<2||x>29||y<2||y>29);
    p[y*32+x] = edge ? 0x00000000u : (((x+y)&3u)==0u ? 0xff68d8ffu : 0xff40a4efu);
  }
  for(uint32_t c=0;c<16;c++) {
    uint32_t px = 0xff000000u | (quant(pal8[c][0])<<16) | (quant(pal8[c][1])<<8) | quant(pal8[c][2]);
    volatile uint32_t *q = (volatile uint32_t *)(uintptr_t)(DOT + c*16u);
    q[0]=px; q[1]=px; q[2]=px; q[3]=px;
  }
  // The sprite atlas is the embedded, PC-converted sheet; nothing to generate
  // at runtime for it.
  barrier();
}

// ---- OAM sprite pass: decode attr0/attr1/attr2 and emit one blit each ----
static void draw_oam(uint32_t back, uint32_t *drawn) {
  uint32_t n=0;
  for(int i=1;i<=11;i++) {
    u16 a0=OAM[i].attr0, a1=OAM[i].attr1, a2=OAM[i].attr2;
    if(a0 & OBJ_DISABLE) continue;
    if(((a1>>14)&3u)!=2u) continue;                 // only 32x32 sprites here
    int gx = a1 & 0x1FF, gy = a0 & 0xFF;
    int tile = a2 & 0x3FF;
    if(tile < OAM_FIRST_TILE) continue;
    int s = (tile - OAM_FIRST_TILE) / 16;
    if(s < 0 || s >= OAM_SPRITES) continue;
    int hf = (a1>>12)&1;
    int sx = FX + ((gx-48)<<1) - 16;
    int sy = FY + (gy<<1) - 16;
    if(sx < FIELD_X || sy < FIELD_Y || sx+32 > FIELD_X+FIELD_W || sy+32 > FIELD_Y+FIELD_H) continue;
    cmd(3, (hf?ATLASF:ATLAS) + (uint32_t)s*4096u,
        back + (uint32_t)sy*STRIDE + (uint32_t)sx*4, 32,32, 128, 0,0,255);
    n++;
  }
  *drawn = n;
}

// Formation state, seeded from the original level-1 segment table.
static int segx[11], segy[11], seghp[11];
static u16 segtile[11];
static u8  segpat[11];

static const int rowspacing[11] = {0, 32, 32, 32, 64, 64, 64, 96, 96, 96, 120};
static int ry;          // formation descent
static int level_cur;

static const TigermothDetail *const levels[11] = {
  &play_tigermoth_level1,  &play_tigermoth_level2,  &play_tigermoth_level3,
  &play_tigermoth_level4,  &play_tigermoth_level5,  &play_tigermoth_level6,
  &play_tigermoth_level7,  &play_tigermoth_level8,  &play_tigermoth_level9,
  &play_tigermoth_level10, &play_tigermoth_level11};

// Reload the segment table from the original level data and reset the descent.
static void load_level(int l) {
  const TigermothDetail *d = levels[l];
  level_cur = l;
  for(int i=0;i<11;i++) {
    const TigermothSegment *sg = &d->Head + i;
    segx[i]   = sg->X >> 8;
    seghp[i]  = sg->Health;
    segtile[i]= sg->SpriteID;
    segpat[i] = sg->BulletPattern;
    segy[i]   = 0;
    OAM[i+1].attr0 = OBJ_DISABLE;
    OAM[i+1].attr1 = 0;
    OAM[i+1].attr2 = 0;
  }
  ry = 0;
}

void main(void) {
  REG(SYSTEM_UART_0_IO_CTRL+8)=107; REG(SYSTEM_UART_0_IO_CTRL+12)=7;
  puts_("\r\nTIGERMOTH native game layer on Ti60\r\n");
  if(B(0)!=0x424c5431u || V(0)!=0x56494431u) { puts_("ID FAIL\r\n"); for(;;){} }
  uint32_t t0=tick();
  while(!(B(4)&8) || !(V(4)&4)) if((uint32_t)(tick()-t0)>200000000u) break;

  init_art();
  raninit(44);
  InitBullets();
  player_dead=0; player_x=120; player_y=140;

  // Seed the formation from the real level data (original stage_play_leveldata.c).
  load_level(8);   /* start at level 9: 9 live segments, all five sprite tiles */

  for(uint32_t fb=FB0; fb<=FB1; fb+=FB1-FB0) {
    fill(fb,0,0,640,480,BG);
    fill(fb,FIELD_X,FIELD_Y,FIELD_W,FIELD_H,FIELD);
    fill(fb,FIELD_X,FIELD_Y-4,FIELD_W,4,CAP);
    fill(fb,FIELD_X,FIELD_Y+FIELD_H,FIELD_W,4,CAP);
  }
  uint32_t front=FB0, frame=0, hits=0, oamdrawn=0;
  present(front);

  int delay=4, tframe=0;
  for(;;) {
    // Development convenience: 'R' on the UART jumps back to the on-chip
    // bootloader so a new image can be sent without reprogramming the FPGA.
    if(((REG(SYSTEM_UART_0_IO_CTRL+4)>>24)&0xff)!=0u) {
      if(((char)(REG(SYSTEM_UART_0_IO_CTRL)&0xff))=='R') ((void (*)(void))(uintptr_t)0xf9000000u)();
    }
    uint32_t k=keys();
    if(k&1u) player_x-=3;
    if(k&2u) player_x+=3;
    if(player_x<50) player_x=50;
    if(player_x>176) player_x=176;
    frame_time=(frame_time+1)&31;
    if(ry<70) ry++;
    if(frame!=0u && (frame%900u)==0u) load_level((level_cur+1)%11);   // next stage

    // Write the segments into OAM exactly like UpdateTigermoth() does, then
    // fire every TIGER_BULLET_DELAY frames per segment BulletPattern.
    for(int i=0;i<11;i++) {
      segy[i] = ry + rowspacing[i] - 24;      // -24 is the level's initial Y
      if(segtile[i]==0 || seghp[i]==0) { OAM[i+1].attr0 |= OBJ_DISABLE; continue; }
      OAM[i+1].attr0 = OBJ_Y(segy[i] - 16) | ATTR0_COLOR_16 | ATTR0_SQUARE;
      OAM[i+1].attr1 = OBJ_X(segx[i] - 16) | ATTR1_SIZE_32 | ((i-1)%3==2 ? OBJ_HFLIP : 0);
      OAM[i+1].attr2 = OBJ_CHAR(segtile[i]) | ATTR2_PRIORITY(2);
    }
    if(--delay==0) {
      for(int i=0;i<11;i++) {
        if(segtile[i]==0 || seghp[i]==0) continue;
        int patternindex = (segpat[i]<<5) + tframe;
        int spreadindex = play_tigermoth_patterns[patternindex];
        if(spreadindex>0) ProcessSpread(segx[i], segy[i]+12, &play_tigermoth_shotspreads[spreadindex-1]);
      }
      delay=4;
      tframe=(tframe+1)&0x1F;
    }

    dqn=0;
    UpdateBullets();
    UpdateBullets();
    UpdateBullets();

    uint32_t back=(front==FB0)?FB1:FB0;
    fill(back,FIELD_X,FIELD_Y,FIELD_W,FIELD_H,FIELD);
    for(int i=0;i<dqn;i++) {
      int sx = FX + (((int)dqx[i]-48)<<1);
      int sy = FY + ((int)dqy[i]<<1);
      cmd(2, DOT + (uint32_t)dqc[i]*16u, back + (uint32_t)sy*STRIDE + (uint32_t)sx*4, 2,2, 8, 0,0,255);
    }
    draw_oam(back, &oamdrawn);
    cmd(4, PLAYER, back + (uint32_t)344u*STRIDE + (uint32_t)(FX+((int)player_x-48)*2-16)*4, 32,32, 128, 0,0,255);

    barrier(); present(back);
    front=back; frame++;
    M(0)=0x0dd00003u; M(4)=frame; M(8)=V(0x14); M(12)=hits;
    if(frame<=1u || (frame%120u)==0u) {
      report("GAME frame=",frame); report("DOTS=",(uint32_t)dqn);
      report("OAM sprites=",oamdrawn); report("ACTIVE bullets=",(uint32_t)activebullets);
      report("SCAN frames=",V(0x14)); report("UNDERFLOW=",V(0x18));
      report("AXI errors=",V(0x1c)); report("HITS=",hits);
    }
  }
}
