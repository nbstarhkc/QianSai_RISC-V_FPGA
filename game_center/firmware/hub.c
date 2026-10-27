/* Boot game center: the launcher the board starts in.

   Layout: a 4x hardware-scaled title, a numbered game list on the left with a
   launch button, and a preview panel on the right that shows a real gameplay
   capture of the selected game (firmware/locale/gc_previews.c, produced by
   game_center/scripts/make_previews.py from frames grabbed off the board).

   Two things are worth knowing before editing this file:

   - Headings use draw_text_big(), i.e. the 32x32 Chinese font at 1x/2x. The
     16x16 font is never magnified: that is what made complex characters look
     merged and out of proportion in the previous launcher.
   - Everything is drawn through the main firmwareXs proven two-pass protocol
     (ui_geom_begin -> ui_text_begin -> present). Geometry commands are queued
     first, glyphs follow in command order, and the CPU never writes text while
     a DMA fill is still in flight over the same pixels. */
#include "game.h"
#include "gc_common.h"
#include "usb_gamepad.h"
#include "kit/save.h"
#include "locale/font_zh.h"
#include "locale/gc_previews.h"

#define HEADER_H 68
#define HDR_X    (W-236)          /* left edge of the right-hand status block */
#define LIST_X   8
#define LIST_W   244
#define LIST_Y   74
#define ROW_H    38
#define BTN_Y    (LIST_Y+GC_NGAMES*ROW_H+8)
#define BTN_H    28
#define PV_X     260
#define PV_Y     74
#define PV_W     372
#define PV_H     226
#define IMG_X    (PV_X+(PV_W-(int)GC_PREVIEW_W)/2)
#define IMG_Y    (PV_Y+4)
#define IMG_STRIDE ((uint32_t)GC_PREVIEW_W*4u)

/* ARGB scratch for the selected preview. It has to live inside the engine DMA
   window 0x00100000..0x004FFFFF; this hole sits between the Kit sprite atlas
   (0x00300000..0x00362B00) and the Kit ground atlas (0x003A0000..0x003E0000),
   so it is free while the launcher owns the screen and every game re-uploads
   its own art when it starts. */
#define PV_SCRATCH 0x00363000u

const GcGame gc_games[GC_NGAMES]={
  { "SURVIVOR","SURVIVOR KIT 1.7","ROGUELIKE",
    "384 ENEMY HORDE SURVIVOR",
    "2.5D AFFINE SPRITES AND 9 WEAPONS",
    "WASD MOVE F/A FIRE X RENDER Q HUB",0xff4ade80u,0 },
#ifndef DEMO_ONLY
  { "THUNDER SHMUP","THUNDER SHMUP","VERTICAL",
    "VERTICAL ARCADE SHOOTER",
    "ENEMY WAVES AND METEORS",
    "A D MOVE  F/A FIRE  Q/START HUB",0xff38bdf8u,1 },
  { "QUANTUM BURST","QUANTUM BURST","SCROLLING",
    "SCROLLING SPACE FLIGHT",
    "HOMING MINES AND A SCROLLING STAGE",
    "WASD MOVE  K/B PAUSE  Q/START HUB",0xffa78bfau,2 },
  { "DUNGEON ECS","DUNGEON ECS","DUNGEON",
    "DUNGEON SURVIVOR CRAWLER",
    "BOUNCING DAGGERS GHOST SWARM",
    "WASD MOVE  F/A CONFIRM  R RETRY  Q/START HUB",0xff34d399u,3 },
  { "rRootage","rRootage","BULLET HELL",
    "40 STAGES AND FOUR GAME MODES",
    "GEOMETRIC BOSSES LASERS AND BULLETS",
    "WASD MOVE  F/A FIRE  K/B MODE  Q/START HUB",0xffffd45eu,4 },
#endif
};

static int      hub_sel GC_DDR;
static int      hub_preview GC_DDR;      /* index currently in PV_SCRATCH (-1: none) */
static uint32_t hub_frame GC_DDR;
static uint32_t hub_plays[GC_NGAMES] GC_DDR;
static uint32_t hub_rnd GC_DDR;
static uint32_t hub_stars_done GC_DDR;
static int16_t  hub_sx[48] GC_DDR, hub_sy[48] GC_DDR;
static uint8_t  hub_ss[48] GC_DDR;

static uint32_t hub_random(void) { hub_rnd=hub_rnd*1103515245u+12345u; return hub_rnd>>9; }

static void hub_stars_init(void) {
  hub_rnd=0x9e3779b9u;
  for(int i=0;i<48;i++) {
    hub_sx[i]=(int16_t)(hub_random()%W);
    hub_sy[i]=(int16_t)(hub_random()%H);
    hub_ss[i]=(uint8_t)(1u+(hub_random()%2u));
  }
}

static void outline(uint32_t fb,int x,int y,int w,int h,int t,uint32_t c) {
  ui_rect(fb,x,y,w,t,c); ui_rect(fb,x,y+h-t,w,t,c);
  ui_rect(fb,x,y,t,h,c); ui_rect(fb,x+w-t,y,t,h,c);
}

/* Per-channel blend, t=0 -> a, t=255 -> b. */
static uint32_t mix(uint32_t a,uint32_t b,unsigned t) {
  unsigned r=(((a>>16)&255u)*(255u-t)+((b>>16)&255u)*t)/255u;
  unsigned g=(((a>>8)&255u)*(255u-t)+((b>>8)&255u)*t)/255u;
  unsigned v=((a&255u)*(255u-t)+(b&255u)*t)/255u;
  return 0xff000000u|(r<<16)|(g<<8)|v;
}

/* Advance width of a localised string in the 1x UI font: ASCII cells are 9 px
   (8 px glyph + 1 px gap), Chinese cells 16 px - the same rule draw_text uses,
   so right-aligned labels line up exactly. */
static int text_w(const char *text) {
  const unsigned char *s=(const unsigned char *)localize(text);
  int w=0;
  while(*s) {
    uint32_t cp=*s++;
    if(cp>=0xe0u&&cp<=0xefu&&s[0]&&s[1]&&(s[0]&0xc0)==0x80&&(s[1]&0xc0)==0x80){s+=2;w+=16;}
    else if(cp>=0xc2u&&cp<=0xdfu&&s[0]&&(s[0]&0xc0)==0x80){s++;w+=16;}
    else w+=9;
  }
  return w;
}

/* Advance width of a number drawn with ui_num(): 9 px per ASCII digit. */
static int num_w(uint32_t v) {
  int n=1;
  while(v>=10u){v/=10u;n++;}
  return n*9;
}

/* --------------------------------------------------------------- preview art
   Decode the selected table (palette indices, fixed-block deflate) straight
   into the DMA scratch as ARGB, so the panel costs one COPY per frame.
   gc_inflate() lives in gc_common.c; the hub only owns the address, because a
   COPY source has to sit inside 0x00100000..0x004FFFFF. */
#define PV_TOTAL ((uint32_t)GC_PREVIEW_W*(uint32_t)GC_PREVIEW_H)

/* Called only when the selection changes, and once when the launcher starts
   (a game may have reused the scratch area in the meantime). */
static void preview_upload(int idx) {
  uint32_t nbytes=0;
  const uint8_t *src=gc_preview_comp((unsigned)idx,&nbytes);
  const uint32_t *pal=gc_preview_palette((unsigned)idx);
  if(!src||!pal){
    blit_fence();for(unsigned i=0;i<PV_TOTAL;i++)REG(PV_SCRATCH+i*4)=0xff0a1120u;
    sync_cache();return;
  }
  blit_fence();                       /* the previous frame's COPY must be done */
  volatile uint32_t *dst=(volatile uint32_t *)PV_SCRATCH;
  if(gc_inflate(src,nbytes,(void *)dst,PV_TOTAL,pal)!=(int)PV_TOTAL) {
    /* Obvious marker instead of a silently half-drawn panel. */
    for(uint32_t i=0;i<PV_TOTAL;i++) dst[i]=((i/8u)&1u)?0xffb91c1cu:0xff1e293bu;
    report("PREVIEW decode failed idx=",(uint32_t)idx);
  }
  sync_cache(); barrier();
}

static void preview_frame(uint32_t fb,uint32_t f) {
  const GcGame *g=&gc_games[hub_sel];
  uint32_t accent=g->accent;
  unsigned pulse=(f/16u)&1u;
  /* panel body, top accent bar and corner brackets */
  ui_rect(fb,PV_X,PV_Y,PV_W,PV_H,0xff0a1120u);
  ui_rect(fb,PV_X,PV_Y,PV_W,2,accent);
  outline(fb,PV_X,PV_Y,PV_W,PV_H,1,0xff23314fu);
  ui_rect(fb,PV_X,PV_Y,14,2,pulse?0xffffffffu:accent);
  ui_rect(fb,PV_X+PV_W-14,PV_Y,14,2,pulse?0xffffffffu:accent);
  ui_rect(fb,PV_X,PV_Y+PV_H-2,PV_W,2,mix(0xff0a1120u,accent,120));
  /* screenshot: 1 px frame plus the real frame straight from the board */
  outline(fb,IMG_X-2,IMG_Y-2,(int)GC_PREVIEW_W+4,(int)GC_PREVIEW_H+4,1,0xff2c3d63u);
  ui_image(fb,PV_SCRATCH,IMG_X,IMG_Y,(int)GC_PREVIEW_W,(int)GC_PREVIEW_H,IMG_STRIDE);
  /* caption separator under the screenshot */
  ui_rect(fb,IMG_X,IMG_Y+(int)GC_PREVIEW_H+2,(int)GC_PREVIEW_W,1,
          mix(0xff0a1120u,accent,90));
}

static void list_card(uint32_t fb,int i,uint32_t f) {
  const GcGame *g=&gc_games[i];
  int x=LIST_X, y=LIST_Y+i*ROW_H, w=LIST_W, h=ROW_H-4;
  unsigned sel=(i==(int)hub_sel);
  uint32_t accent=g->accent;
  unsigned pulse=(f/16u)&1u;
  uint32_t bg=sel?mix(0xff101a2eu,accent,26):0xff0c1322u;
  if(sel&&pulse)accent=mix(accent,0xffffffffu,50);
  ui_rect(fb,x,y,w,h,bg);
  ui_rect(fb,x,y,w,1,sel?mix(0xff1a2740u,accent,90):0xff161e30u);
  ui_rect(fb,x,y,sel?5:3,h,sel?accent:0xff22304eu);
  if(sel)outline(fb,x,y,w,h,1,accent);
  /* index chip */
  ui_rect(fb,x+13,y+8,22,18,0xff0a101du);
  outline(fb,x+13,y+8,22,18,1,sel?accent:0xff243044u);
}

static void list_card_text(uint32_t fb,int i) {
  const GcGame *g=&gc_games[i];
  int x=LIST_X, y=LIST_Y+i*ROW_H;
  unsigned sel=(i==(int)hub_sel);
  ui_num(fb,x+20,y+9,i+1,sel?0xffffffffu:0xff7c8ba4u);
  /* Eight Latin letters need 144 px at 2x; the Chinese heading-s 4x ASCII
   * fallback would use 288 px and spill into the preview panel. */
#ifndef DEMO_ONLY
  if(i==GC_RROOTAGE)
    draw_text_scaled(fb,x+46,y+9,2,g->name,sel?0xffffffffu:0xff93a5bfu);
  else
#endif
    draw_text_big(fb,x+46,y+1,1,g->name,sel?0xffffffffu:0xff93a5bfu);
}

static void launch_button(uint32_t fb,uint32_t f) {
  const GcGame *g=&gc_games[hub_sel];
  uint32_t accent=g->accent;
  unsigned pulse=(f/16u)&1u;
  ui_rect(fb,LIST_X,BTN_Y,LIST_W,BTN_H,mix(accent,0xff000000u,pulse?70u:110u));
  ui_rect(fb,LIST_X,BTN_Y,LIST_W,1,mix(accent,0xffffffffu,110));
  outline(fb,LIST_X,BTN_Y,LIST_W,BTN_H,1,accent);
  ui_rect(fb,LIST_X+12,BTN_Y+5,20,18,0xff0b1220u);
}

static void hud_panel(uint32_t fb) {
  const GcGame *g=&gc_games[hub_sel];
  uint32_t accent=g->accent;
  /* header band, accent rule, footer band */
  ui_rect(fb,0,0,W,HEADER_H,mix(0xff060a12u,accent,20));
  ui_rect(fb,0,HEADER_H,W,2,accent);
  ui_rect(fb,0,HEADER_H+2,W,1,0xff1b2740u);
  ui_rect(fb,0,H-58,W,58,0xff070b13u);
  ui_rect(fb,0,H-58,W,2,mix(0xff070b13u,accent,150));
  ui_rect(fb,0,H-56,W,1,0xff141d2fu);
  /* header decoration: a short accent tick next to the title block */
  ui_rect(fb,HDR_X-16,10,3,16,mix(accent,0xff000000u,40));
  ui_rect(fb,HDR_X-16,30,3,28,accent);
}

static void chips_geom(uint32_t fb) {
  uint32_t aff=B(0x4c)==0x41464631u, vec=KVEC(0)==0x56454331u;
  uint32_t ring=B(0xbc)==0x46455431u, rdp=B(0xa8)==0x52445032u;
  const unsigned on[4]={aff,vec,ring,rdp};
  for(int i=0;i<4;i++) ui_rect(fb,HDR_X+2+i*45,48,6,6,on[i]?0xff22c55eu:0xff3a465cu);
}

static void chips_text(uint32_t fb) {
  uint32_t aff=B(0x4c)==0x41464631u, vec=KVEC(0)==0x56454331u;
  uint32_t ring=B(0xbc)==0x46455431u, rdp=B(0xa8)==0x52445032u;
  const unsigned on[4]={aff,vec,ring,rdp};
  const char *names[4]={"AFF1","VEC1","RING","RDP2"};
  for(int i=0;i<4;i++)
    ui_label(fb,HDR_X+14+i*45,42,names[i],on[i]?0xff9fb2cdu:0xff4a566du);
}

/* ------------------------------------------------------------------- layers
   Geometry pass: background, panels, cards, the preview COPY and the button. */
/* --- gamepad motion settings page (Y in the launcher) ----------------------

   The pad fuses its own six-axis and drives the right stick, so the only thing
   the board can tune is the shape of that stream. Every setting is per axis:
   the pad's own mapping couples them (a sideways tilt reports a forward/back
   component too), and a shared dead zone or gain cannot separate an intended
   tilt from that leakage.

   The page owns the whole frame. It has to: this firmware draws geometry first
   and glyphs second, so a background painted in the geometry pass still sits
   *under* the launcher's own labels - which is exactly how the first version of
   this page ended up with two sets of text overlapping. Skipping the launcher
   entirely (see hub_body/hub_body_text) is the only layout that is guaranteed
   to have nothing on top. */
#define MP_W 520
#define MP_H 244
#define MP_X ((W-MP_W)/2)
#define MP_Y ((H-MP_H)/2)
#define MP_ROW(i) (MP_Y+56+(i)*28)
#define MP_BAR_W 80
#define MP_COL_X (MP_X+176)       /* left edge of the X column's bar */
#define MP_COL_Y (MP_X+356)       /* left edge of the Y column's bar */
#define MP_VAL_X (MP_X+312)       /* right edge of the X column's number */
#define MP_VAL_Y (MP_X+MP_W-28)   /* right edge of the Y column's number */

static int hub_motion GC_DDR;      /* settings page open */
static int hub_mot_cell GC_DDR;    /* 0..7: row * 2 + axis */
static int hub_mot_dirty GC_DDR;

/* Decimal with the sign first: ui_num() is unsigned and these are signed. */
static char *mot_dec(char *p,int v) {
  if(v<0){*p++='-';v=-v;}
  char t[8];int n=0;
  if(!v){*p++='0';return p;}
  while(v){t[n++]=(char)('0'+v%10);v/=10;}
  while(n)*p++=t[--n];
  return p;
}
static char *mot_str(char *p,const char *s) { while(*s)*p++=*s++; return p; }

static int mot_row(void) { return hub_mot_cell/2; }
static int mot_axis(void) { return hub_mot_cell&1; }

/* A setting's value as text. Sensitivity is Q8, so it is shown as a fixed-point
   multiple (1.00X is exactly unity) instead of a raw count. */
static void mot_value_text(char *out,int row,int axis) {
  char *p=out;
  unsigned v=gc_motion_value(row,axis);
  if(row==GC_MOT_ROW_GAIN) {
    unsigned c=v*100u/256u;
    p=mot_dec(p,(int)(c/100u)); *p++='.'; *p++=(char)('0'+(c/10u)%10u); *p++=(char)('0'+c%10u); *p++='X';
  } else if(row==GC_MOT_ROW_INV) {
    if(v) { *p++='O'; *p++='N'; }
    else  { *p++='O'; *p++='F'; *p++='F'; }
  } else {
    p=mot_dec(p,(int)v);
  }
  *p=0;
}

static void mot_bar(uint32_t fb,int y,int axis,unsigned num,unsigned den) {
  int x=axis?MP_COL_Y:MP_COL_X;
  ui_rect(fb,x,y,MP_BAR_W,10,0xff1e293bu);
  if(den) {
    int fw=(int)((uint32_t)MP_BAR_W*num/den);
    if(fw>MP_BAR_W)fw=MP_BAR_W;
    if(fw>0)ui_rect(fb,x,y,fw,10,axis?0xff38bdf8u:0xff4ade80u);
  }
}

static void motion_panel_geom(uint32_t fb) {
  ui_rect(fb,0,0,W,H,0xff05070eu);                          /* the frame is ours */
  ui_rect(fb,0,MP_Y-28,W,MP_H+56,0xff0a1020u);
  ui_rect(fb,MP_X+4,MP_Y+4,MP_W,MP_H,0xff05070du);          /* shadow */
  ui_rect(fb,MP_X,MP_Y,MP_W,MP_H,0xff0d1526u);              /* body */
  ui_rect(fb,MP_X,MP_Y,MP_W,2,0xff8be3ffu);                 /* accent */
  outline(fb,MP_X,MP_Y,MP_W,MP_H,1,0xff2c3d63u);
  ui_rect(fb,MP_X,MP_Y+34,MP_W,1,0xff23314fu);
  /* Selected cell as a frame, not a fill: a filled box reads as a bar that is
     already part full, which is exactly the wrong thing to say next to bars. */
  {
    int axis=mot_axis(),y=MP_ROW(mot_row());
    int cx=axis?MP_COL_Y-6:MP_COL_X-6;
    int cw=(axis?MP_VAL_Y:MP_VAL_X)-cx+2;
    outline(fb,cx-3,y-3,cw+6,22,1,0xff6b8fc7u);
  }
  for(int r=0;r<GC_MOT_ROWS;r++) {
    unsigned den=gc_motion_row_max(r);
    for(int a=0;a<2;a++)
      mot_bar(fb,MP_ROW(r)+2,a,den?gc_motion_value(r,a):0,den);
  }
  ui_rect(fb,MP_X+16,MP_Y+160,MP_W-32,1,0xff23314fu);
  /* Conditioned pair, one meter per axis under its own column. */
  {
    int bw=150,cy=MP_Y+204;
    int bx[2]={MP_X+120,MP_X+330};
    for(int a=0;a<2;a++) {
      int16_t v=a?gc_motion_y():gc_motion_x();
      int len=(int)((int32_t)(v<0?-v:v)*(bw/2))/256;
      if(len>bw/2)len=bw/2;
      ui_rect(fb,bx[a],cy,bw,8,0xff1e293bu);
      if(len>0)ui_rect(fb,v<0?bx[a]+bw/2-len:bx[a]+bw/2,cy+1,len,6,a?0xff38bdf8u:0xff4ade80u);
      ui_rect(fb,bx[a]+bw/2,cy,1,8,0xff475569u);
    }
  }
}

static void motion_panel_text(uint32_t fb) {
  ui_label(fb,MP_X+16,MP_Y+10,"MOTION SETTINGS",0xff8be3ffu);
  ui_label(fb,MP_X+MP_W-24-text_w("Y CLOSE  A SWITCH COLUMN"),MP_Y+10,"Y CLOSE  A SWITCH COLUMN",0xff64748bu);
  /* The active column's header is lit, so the cell frame is never the only clue
     about which axis the next adjustment will hit. */
  ui_label(fb,MP_VAL_X-text_w("X LEFT/RIGHT"),MP_Y+38,"X LEFT/RIGHT",mot_axis()?0xff2f6b46u:0xff4ade80u);
  ui_label(fb,MP_VAL_Y-text_w("Y FWD/BACK"),MP_Y+38,"Y FWD/BACK",mot_axis()?0xff38bdf8u:0xff1e5a78u);
  for(int r=0;r<GC_MOT_ROWS;r++) {
    int sel=(r==mot_row());
    ui_label(fb,MP_X+18,MP_ROW(r),gc_motion_row_name(r),sel?0xffe2e8f0u:0xff94a3b8u);
    for(int a=0;a<2;a++) {
      char v[12];
      unsigned char_sel=(sel&&a==mot_axis());
      mot_value_text(v,r,a);
      /* Nudged up so the number centres on its bar instead of sitting on the
         bar's bottom edge. */
      ui_label(fb,(a?MP_VAL_Y:MP_VAL_X)-text_w(v),MP_ROW(r)-1,v,char_sel?0xffffffffu:0xffcbd5e1u);
    }
  }
  ui_label(fb,MP_X+18,MP_Y+166,"RAW",0xff64748bu);
  ui_label(fb,MP_X+18,MP_Y+184,"OUT",0xff64748bu);
  { char v[40],*p=v; p=mot_str(p,"RX ");p=mot_dec(p,gc_gamepad_rx());p=mot_str(p,"   RY ");p=mot_dec(p,gc_gamepad_ry());*p=0;
    ui_label(fb,MP_X+58,MP_Y+166,v,0xff4ade80u); }
  { char v[40],*p=v; p=mot_str(p,"RX ");p=mot_dec(p,gc_motion_x());p=mot_str(p,"   RY ");p=mot_dec(p,gc_motion_y());*p=0;
    ui_label(fb,MP_X+58,MP_Y+184,v,0xff38bdf8u); }
  ui_label(fb,MP_X+18,MP_Y+222,"UP/DOWN ROW  LEFT/RIGHT VALUE  A COLUMN  B CLOSE",0xff64748bu);
}

static void hub_body(uint32_t fb) {
  /* The settings page replaces the frame instead of covering it: glyphs are
     drawn after geometry, so anything the launcher paints would come out on top
     of the page's background. */
  if(hub_motion) { motion_panel_geom(fb); return; }
  uint32_t f=hub_frame;
  uint32_t accent=gc_games[hub_sel].accent;
  /* vertical gradient with a soft accent glow behind the preview panel */
  for(int y=0;y<H;y+=8) {
    unsigned t=(unsigned)y*255u/(unsigned)(H-1);
    uint32_t c=mix(0xff05070du,0xff101a2fu,t);
    int dy=y-178; if(dy<0)dy=-dy;
    unsigned gl=dy<220?220u-(unsigned)dy:0u;
    c=mix(c,accent,gl*76u/220u);
    ui_rect(fb,0,y,W,8,c);
  }
  /* tech grid, brighter near the middle so the eye lands on the preview */
  uint32_t grid=mix(0xff0c1424u,accent,34u);
  for(int x=0;x<W;x+=32) ui_rect(fb,x,0,1,H,grid);
  for(int y=0;y<H;y+=32) ui_rect(fb,0,y,W,1,grid);
  /* slow starfield */
  for(int i=0;i<48;i++) {
    int sy=(hub_sy[i]+(int)(f*hub_ss[i]))%H;
    ui_rect(fb,hub_sx[i],sy,hub_ss[i],hub_ss[i],(hub_ss[i]>1)?0xff33405cu:0xff1d2739u);
  }
  hud_panel(fb);
  chips_geom(fb);
  for(int i=0;i<GC_NGAMES;i++) list_card(fb,i,f);
  launch_button(fb,f);
  preview_frame(fb,f);
  /* Geometry last so the page lands on top of everything it covers. */
  if(hub_motion) motion_panel_geom(fb);
}

/* Text pass: the same layout, glyphs only. */
static void hub_body_text(uint32_t fb) {
  if(hub_motion) { motion_panel_text(fb); return; }
  const GcGame *g=&gc_games[hub_sel];
  /* title: 32x32 font at 2x = 64 px cells, one descriptor per glyph */
  draw_text_big(fb,12,2,2,"GAME CENTER",0xff8be3ffu);
  ui_label(fb,HDR_X,4,"RISC-V + FPGA  TI60F225",0xff64748bu);
  #ifdef DEMO_ONLY
  ui_label(fb,HDR_X,22,"HDMI 640X480 60   DEMO",0xff94a3b8u);
#else
  ui_label(fb,HDR_X,22,"HDMI 640X480 60   5 GAMES",0xff94a3b8u);
#endif
  /* Live gamepad readout: proves at a glance whether the FPGA sees the
     receiver and which direction/button it is reporting right now. */
  {
    int present=usb_gamepad_present();
    uint32_t st=present?usb_gamepad_state():0;
    uint16_t bt=present?(uint16_t)usb_gamepad_read(USB_GAMEPAD_BUTTONS):0;
    static const char *const dirs[5]={"L","R","U","D","A"};
    static const uint16_t bits[4]={USB_GAMEPAD_BTN_B,USB_GAMEPAD_BTN_X,
                                   USB_GAMEPAD_BTN_START,USB_GAMEPAD_BTN_BACK};
    static const char *const btns[4]={"B","X","S","T"};
    ui_label(fb,244,8,"PAD",0xff64748bu);
    /* Test the documented macros, not raw bit0: bit0 of the state word is the
       report counter's LSB, so a hardcoded mask made this label flicker in
       step with the receiver's reports. */
    ui_label(fb,280,8,(st&USB_GAMEPAD_VALID)?"LIVE":"NO LINK",(st&USB_GAMEPAD_VALID)?0xff22c55eu:0xfff87171u);
    for(int i=0;i<5;i++)
      ui_label(fb,244+i*17,26,dirs[i],(st&(USB_GAMEPAD_LEFT<<i))?0xff4ade80u:0xff334155u);
    for(int i=0;i<4;i++)
      ui_label(fb,335+i*17,26,btns[i],(bt&bits[i])?0xff4ade80u:0xff334155u);
  }
  chips_text(fb);

  for(int i=0;i<GC_NGAMES;i++) list_card_text(fb,i);

  /* launch button */
  ui_label(fb,LIST_X+17,BTN_Y+5,"F",0xffffffffu);
  ui_label(fb,LIST_X+44,BTN_Y+5,"LAUNCH",0xff0b1220u);

  /* preview caption: full title, one-line description and the genre badge */
  ui_label(fb,IMG_X+2,IMG_Y+(int)GC_PREVIEW_H+6,g->title,0xfff1f5f9u);
  ui_label(fb,PV_X+PV_W-14-text_w(g->tag),IMG_Y+(int)GC_PREVIEW_H+6,g->tag,g->accent);
  ui_label(fb,IMG_X+2,IMG_Y+(int)GC_PREVIEW_H+22,g->l1,0xff94a3b8u);

  /* footer */
  ui_label(fb,12,H-52,"A D/STICK SELECT  F/A LAUNCH  1-5 QUICK  Q/START BACK",0xffcbd5e1u);
  {
    int nw=num_w(hub_plays[hub_sel]);
    ui_num(fb,W-24-nw,H-52,hub_plays[hub_sel],0xffe2e8f0u);
    ui_label(fb,W-24-nw-8-text_w("PLAYS"),H-52,"PLAYS",0xff94a3b8u);
  }
  ui_label(fb,12,H-36,g->keys,0xff86efacu);
  {
    uint32_t uf=V(0x18), ax=V(0x1c);
    const char *s=(uf||ax)?"LINK ERR":"LINK OK";
    uint32_t c=(uf||ax)?0xfff87171u:0xff22c55eu;
    ui_label(fb,W-24-text_w(s),H-36,s,c);
  }
  ui_label(fb,12,H-20,"X DEMOS  9 DEMOS  Y MOTION  STARTx3 BENCH",0xff86efacu);
  /* Live stick vectors (Q8) so an unreported axis is visible immediately.
     RX/RY is the motion channel: a Flydigi pad fuses its six-axis and drives
     the right stick on the Xbox wire, so after the pad is configured for
     motion this pair is the only on-board evidence that it arrived. */
  {
    char v[32];int n=0;
    int ax=gc_gamepad_axis_x(),ay=gc_gamepad_axis_y();
    int rx=gc_gamepad_rx()*256/32767,ry=gc_gamepad_ry()*256/32767;
    v[n++]='X';
    if(ax<0){v[n++]='-';ax=-ax;}else v[n++]='+';
    v[n++]=(char)('0'+ax/100);
    v[n++]=(char)('0'+(ax/10)%10);
    v[n++]=(char)('0'+ax%10);
    v[n++]=' ';v[n++]='Y';
    if(ay<0){v[n++]='-';ay=-ay;}else v[n++]='+';
    v[n++]=(char)('0'+ay/100);
    v[n++]=(char)('0'+(ay/10)%10);
    v[n++]=(char)('0'+ay%10);
    v[n++]=' ';v[n++]='R';
    v[n++]='X';
    if(rx<0){v[n++]='-';rx=-rx;}else v[n++]='+';
    v[n++]=(char)('0'+rx/100);
    v[n++]=(char)('0'+(rx/10)%10);
    v[n++]=(char)('0'+rx%10);
    v[n++]=' ';v[n++]='R';
    v[n++]='Y';
    if(ry<0){v[n++]='-';ry=-ry;}else v[n++]='+';
    v[n++]=(char)('0'+ry/100);
    v[n++]=(char)('0'+(ry/10)%10);
    v[n++]=(char)('0'+ry%10);
    v[n]=0;
    ui_label(fb,W-24-text_w(v),H-20,v,0xff64748bu);
  }
  if(hub_motion) motion_panel_text(fb);
}

static void draw_hub(uint32_t fb) {
  /* Geometry first, glyphs second: ui_text_begin() fences when the glyphs are
     CPU-drawn, so a queued fill can never land on top of a finished label. The
     geometry is issued once - ui_image() only exists in the first pass. */
  ui_geom_begin(fb);
  hub_body(fb);
  ui_text_begin();
  hub_body_text(fb);
  ui_end();
}

/* Diag: re-render the hub with the CPU reference renderer into the other
   framebuffer and count differing pixels, the same check the Kit HUD uses.
   Called only for a host 'P' grab, so it never costs gameplay frames. */
static void hub_audit(uint32_t fb) {
  uint32_t other=(fb==FB0)?FB1:FB0;
  uint32_t bad=0, first_x=0, first_y=0;
  ui_set_software(1);
  draw_hub(other);
  ui_set_software(0);
  sync_cache(); barrier();
  for(uint32_t y=0;y<H;y++)for(uint32_t x=0;x<W;x++)
    if(REG(fb+y*STRIDE+x*4u)!=REG(other+y*STRIDE+x*4u)) {
      if(!bad){first_x=x;first_y=y;}
      bad++;
    }
  report("HUBAUDIT total=",bad);
  report("  at=",(first_x<<16)|(first_y&0xffffu));
}

/* Three menu-button presses inside 1.2 s open the system benchmark; keyboard 6
   is the direct entry. CLINT ticks are 10 ns. */
#define HUB_BENCH_GAP    40000000u
#define HUB_BENCH_WINDOW 120000000u
static uint32_t hub_bench_tap GC_DDR;
static uint8_t  hub_bench_count GC_DDR;

int gc_run_hub(uint32_t *fbin) {
  uint32_t fb=*fbin;
  if(!hub_stars_done) { hub_stars_init(); hub_stars_done=1; }
  if(hub_sel<0||hub_sel>=GC_NGAMES)hub_sel=0;
  ui_set_software(0);
  hub_frame=0;
  hub_preview=-1;                 /* force a fresh preview upload */
  gc_reset_input();
  /* Load the journal once per power cycle before the motion page can be opened,
     for two reasons: the page then shows what was actually saved instead of the
     defaults, and any record it later commits carries the player's real
     progress rather than a zeroed ksave. Idempotent, so returning to the hub
     from a game does not reload and lose the current session. */
  kit_save_init();
  report("motion_x=",((uint32_t)gc_motion_value(GC_MOT_ROW_DZ,GC_MOT_AXIS_X)<<16)|gc_motion_value(GC_MOT_ROW_GAIN,GC_MOT_AXIS_X));
  report("  motion_y=",((uint32_t)gc_motion_value(GC_MOT_ROW_DZ,GC_MOT_AXIS_Y)<<16)|gc_motion_value(GC_MOT_ROW_GAIN,GC_MOT_AXIS_Y));
  report("  motion_inv=",gc_motion_value(GC_MOT_ROW_INV,GC_MOT_AXIS_X)|(gc_motion_value(GC_MOT_ROW_INV,GC_MOT_AXIS_Y)<<1));
  gc_uart_report("hub","boot");
  for(;;) {
    GcInput in=gc_poll();
    int launch=0;
    if(hub_motion) {
      /* The page owns the pad while it is up: the list underneath must not move
         and a game must not start under it. Y toggles, B/Start/Q closes. */
      int close=(in.rise&(GC_Y|GC_B))||in.ch=='y'||in.back;
      if(close) {
        hub_motion=0;
        if(hub_mot_dirty) {
          hub_mot_dirty=0;
          /* Load the journal once per power cycle before writing: ksave is only
             populated by that load, and a record written from a zeroed ksave
             would wipe the player's progress. */
          kit_save_init();
          report("motion_save=",(uint32_t)(kit_save_motion()==1?1u:0u));
          gc_uart_report("hub","motion");
        }
      } else {
        /* Up/down picks a row inside the current column, left/right adjusts it
           (values wrap at both ends), and A moves between the X and Y columns.
           Stepping by two used to keep the column pinned - the previous version
           could not reach the Y column at all - and left/right cannot carry the
           column switch because it is already the value adjuster. */
        if(in.rise&GC_UP)    hub_mot_cell=(hub_mot_cell+6)%8;
        if(in.rise&GC_DOWN)  hub_mot_cell=(hub_mot_cell+2)%8;
        if(in.rise&GC_LEFT)  gc_motion_adjust(mot_row(),mot_axis(),-1),hub_mot_dirty=1;
        if(in.rise&GC_RIGHT) gc_motion_adjust(mot_row(),mot_axis(),+1),hub_mot_dirty=1;
        if(in.rise&GC_A)     { hub_mot_cell=(mot_row()*2)+(mot_axis()^1); }
      }
    } else if((in.rise&GC_X)||in.ch=='9') {
      gc_run_presentation(&fb);
      hub_preview=-1;
      gc_reset_input();
    } else if(in.ch=='8') {
      gc_run_solid_barrage(&fb);
      hub_preview=-1;
      gc_reset_input();
    } else if(in.ch=='6') {
      report("bench_entry=",1);
      gc_run_bench(&fb);
      hub_preview=-1;
      gc_reset_input();
    } else if(in.back) {
      const uint32_t now=tick();
      if(!hub_bench_count||(uint32_t)(now-hub_bench_tap)>HUB_BENCH_GAP){
        hub_bench_count=1;hub_bench_tap=now;
      } else {
        hub_bench_count++;
        if(hub_bench_count>=3){
          hub_bench_count=0;hub_bench_tap=0;
          report("bench_entry=",1);
          gc_run_bench(&fb);
          hub_preview=-1;
          gc_reset_input();
        }
      }
    } else if(in.ch=='v') {
      /* Rumble test key (low level, short): the host side can only count
         packets, so press it and judge with your hands. */
      gc_rumble(GC_RUMBLE_TEST,GC_RUMBLE_TEST);
      report("rumble_test ok=",gc_rumble_ok());
    } else if(in.ch=='n') {
      /* Panic stop. If a buzz ever runs away, this is the key that ends it. */
      gc_rumble_stop();
      report("rumble_stop ok=",gc_rumble_ok());
    } else if((in.rise&GC_Y)||in.ch=='y') {
      hub_motion=1; hub_mot_cell=0; hub_mot_dirty=0;
    } else {
      if(in.ch>='1'&&in.ch<'1'+GC_NGAMES){hub_sel=in.ch-'1';launch=1;}
      if(in.rise&GC_LEFT) hub_sel=(hub_sel+GC_NGAMES-1)%GC_NGAMES;
      if(in.rise&GC_RIGHT) hub_sel=(hub_sel+1)%GC_NGAMES;
      if(in.rise&GC_UP) hub_sel=(hub_sel+GC_NGAMES-1)%GC_NGAMES;
      if(in.rise&GC_DOWN) hub_sel=(hub_sel+1)%GC_NGAMES;
      if(in.rise&GC_A) launch=1;
    }
    hub_frame++;
    if(hub_preview!=(int)hub_sel) { preview_upload((int)hub_sel); hub_preview=(int)hub_sel; }
    draw_hub(fb);
    fb=present(fb);
    if(in.grab) {
      present_wait(); sync_cache(); barrier();
      hub_audit(V(0x10));
      gc_capture(V(0x10));
    }
    if(in.hold) gc_hold_for_capture(fb);
    if(launch) {
      hub_plays[hub_sel]++;
      gc_loading_screen(fb,&gc_games[hub_sel],&fb);
      *fbin=fb;
      return hub_sel;
    }
    /* Report often enough that host tools can tell the hub apart from a game
       (both print on a timer), while staying far below the UART budget. */
    if((hub_frame%120u)==0u) gc_uart_report("hub","idle");
  }
}
