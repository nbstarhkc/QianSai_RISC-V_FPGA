/* Rendering: 8x8 bitmap font, the pure-CPU software sprite baseline, and the
   hardware-drawn world/HUD layers. Reads game state through game.h externs. */
#include "game.h"
#include "tile.h"
#include "locale/font_zh.h"
#include "locale/font_big.h"
#include "kit/visual.h"
#include "kit/demo.h"
#include "kit/scene_assets.h"
#define GROUND_BASE (TILES+0xa0000u)


/* ---- 8x8 bitmap font, indexed by character ---- */
static const char font_chars[]=" 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-/.:!";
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
 {0,0,0,0x7e,0,0,0,0},{0x02,0x06,0x0c,0x18,0x30,0x60,0x40,0},
 {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00},
 {0,0x18,0x18,0,0x18,0x18,0,0},{0x18,0x18,0x18,0x18,0x18,0,0x18,0},
};
static const uint8_t *glyph(char c) {
 if(c>='a'&&c<='z') c=(char)(c-'a'+'A');
 for(uint32_t i=0;i<sizeof(font_chars)-1;i++) if(font_chars[i]==c) return font_bits[i];
 return font_bits[0];
}
/* UI draws all DMA geometry first, fences, then writes CPU text. This keeps
   dirty D-cache lines from overwriting subsequent DMA work in the same row. */
static unsigned ui_text,software,force_software;
void (*render_input_service)(void) __attribute__((section(".gcram")));
uint32_t gpu_text=1,lightning_slices=1,gem_cache=1;
/* Cached visible-element counts, maintained by the loops that already visit
   every element with the same margins kit_live_count() used to rescan. The
   storage is in kit/runtime.c so host tests can link it without the renderer. */
extern uint32_t kit_vis_enemies,kit_vis_shots,kit_vis_drops;
uint32_t diag_enemy_marker_us=0,diag_enemy_render_us=0,diag_enemy_visible_sum=0,diag_frames=0;
static uint32_t ascii_pixels[sizeof(font_bits)/sizeof(font_bits[0])][64]
 __attribute__((section(".font_bss"),aligned(64)));
__attribute__((section(".text.ddr"))) void text_gpu_init(void){
 zh_texture_init();
 zh_big_texture_init();
 for(unsigned i=0;i<sizeof(font_bits)/sizeof(font_bits[0]);i++)
  for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)
   ascii_pixels[i][y*8+x]=(font_bits[i][y]&(0x80u>>x))?0xffffffffu:0;
 sync_cache();barrier();
}
__attribute__((section(".text.ddr"))) static void draw_gpu_glyph(uint32_t fb,unsigned x,unsigned y,const uint32_t *pixels,unsigned size,uint32_t color){
 hud_glyphs++;if(hud_skiptext)return;
 if(!pixels||x>=W||y>=H)return;
 Affine a={0};a.x=x;a.y=y;a.w=x+size>W?W-x:size;a.h=y+size>H?H-y:size;
 a.tw=a.th=size;a.du=a.rv=65536;
 blit_affine((uint32_t)(uintptr_t)pixels,fb,&a,color,0);
}
static uint32_t last_hw __attribute__((section(".ddr_bss"))),last_sw __attribute__((section(".ddr_bss"))),last_mode __attribute__((section(".ddr_bss"))),last_elems __attribute__((section(".ddr_bss")));
uint32_t cost_bg __attribute__((section(".ddr_bss"))),cost_enemy __attribute__((section(".ddr_bss"))),cost_copy __attribute__((section(".ddr_bss"))),calls_bg __attribute__((section(".ddr_bss"))),calls_enemy __attribute__((section(".ddr_bss"))),calls_copy __attribute__((section(".ddr_bss")));
/* CPU wall-time per world subsection (tick() cycles), to localise producer gaps.
   Diagnostic counters in cached DDR bss to preserve OCR hot space. */
uint32_t cpu_terrain __attribute__((section(".ddr_bss")));
uint32_t cpu_sort    __attribute__((section(".ddr_bss")));
uint32_t cpu_shadow  __attribute__((section(".ddr_bss")));
uint32_t cpu_body    __attribute__((section(".ddr_bss")));
uint32_t sort_cull __attribute__((section(".ddr_bss")));
uint32_t sort_p0 __attribute__((section(".ddr_bss")));
uint32_t sort_p1 __attribute__((section(".ddr_bss")));
uint32_t cull_e __attribute__((section(".ddr_bss")));
uint32_t cull_d __attribute__((section(".ddr_bss")));
uint32_t cpu_projfx  __attribute__((section(".ddr_bss")));
uint32_t cpu_fence   __attribute__((section(".ddr_bss")));
/* Per-command sub-timers. These are read-modify-written once per submitted
   command, so they live in on-chip .bss: in .ddr_bss they dirtied a DDR line
   that the ring's periodic whole-cache flush then wrote back and re-fetched.
   They are also only updated when prof_cmd is on, because the mtime reads in
   the submit path cost more than the numbers are worth during normal play. */
uint32_t make_ticks, submit_ticks;
uint32_t prof_cmd;   /* '~' enables per-command make/submit timing (costs CPU) */
/* Engine-busy cycles (0x60) completed within each world subsection, so
   starvation = cpu_<stage> wall - stage_eng[stage]. Order: terrain,sort,shadow,
   trail,body,projfx,batchfence,hud. Diagnostic only. */
uint32_t stage_eng[8] __attribute__((section(".ddr_bss")));
__attribute__((section(".text.ddr"))) void draw_text(uint32_t fb,uint32_t x,uint32_t y,const char *text,uint32_t color){
 if(!ui_text)return;
 const unsigned char *s=(const unsigned char *)localize(text);
 while(*s&&x<(uint32_t)W){
  uint32_t cp=*s++,width=9;
  if(cp>=0xe0u&&cp<=0xefu&&s[0]&&s[1]&&(s[0]&0xc0)==0x80&&(s[1]&0xc0)==0x80){cp=((cp&15u)<<12)|((s[0]&63u)<<6)|(s[1]&63u);s+=2;}
  else if(cp>=0xc2u&&cp<=0xdfu&&s[0]&&(s[0]&0xc0)==0x80){cp=((cp&31u)<<6)|(s[0]&63u);s++;}
  if(cp<128){const uint8_t *g=glyph((char)cp);
   if(!software&&affine_present&&gpu_text){
    unsigned any=g[0]|g[1]|g[2]|g[3]|g[4]|g[5]|g[6]|g[7];
    if(any)draw_gpu_glyph(fb,x,y+4,ascii_pixels[((uintptr_t)g-(uintptr_t)font_bits[0])/8],8,color);
    x+=width;continue;
   }
   for(unsigned r=0;r<8&&y+r+4<(unsigned)H;r++)for(unsigned c=0;c<8&&x+c<(unsigned)W;c++)if(g[r]&(0x80u>>c))REG(fb+(y+r+4)*STRIDE+(x+c)*4)=color;
  }else{width=16;
   if(!software&&affine_present&&gpu_text){draw_gpu_glyph(fb,x,y,zh_texture(cp),16,color);x+=width;continue;}
   const uint16_t *g=zh_glyph(cp);
   if(g)for(unsigned r=0;r<16&&y+r<(unsigned)H;r++)for(unsigned c=0;c<16&&x+c<(unsigned)W;c++)if(g[r]&(0x8000u>>c))REG(fb+(y+r)*STRIDE+(x+c)*4)=color;
  }
  x+=width;
 }
}
__attribute__((section(".text.ddr"))) void draw_num(uint32_t fb,uint32_t x,uint32_t y,uint32_t v,uint32_t color){
 char s[12],r[12];unsigned n=0;do{r[n++]=(char)('0'+v%10);v/=10;}while(v);for(unsigned i=0;i<n;i++)s[i]=r[n-1-i];s[n]=0;draw_text(fb,x,y,s,color);
}
/* Raw ASCII text for the game-center hub: identical glyphs to draw_text but it
   deliberately skips localize(), so a hub string can never turn into a 16-pixel
   Chinese glyph and break the card layout. Text still routes through the affine
   glyph path when GPU text is on, so it must be called inside the text pass. */
__attribute__((section(".text.ddr")))
void draw_text_raw(uint32_t fb,uint32_t x,uint32_t y,const char *text,uint32_t color){
 if(!ui_text)return;
 while(*text&&x<(uint32_t)W){
  char c=*text++;
  const uint8_t *g=glyph(c);
  if(!software&&affine_present&&gpu_text){
   unsigned any=g[0]|g[1]|g[2]|g[3]|g[4]|g[5]|g[6]|g[7];
   if(any)draw_gpu_glyph(fb,x,y+4,ascii_pixels[((uintptr_t)g-(uintptr_t)font_bits[0])/8],8,color);
   x+=9;continue;
  }
  for(unsigned r=0;r<8&&y+r+4<(unsigned)H;r++)for(unsigned c2=0;c2<8&&x+c2<(unsigned)W;c2++)
   if(g[r]&(0x80u>>c2))REG(fb+(y+r+4)*STRIDE+(x+c2)*4)=color;
  x+=9;
 }
}
/* ---- Game-center UI hooks -------------------------------------------------
   The hub and the ported games draw through the same two-pass protocol as the
   Kit HUD: DMA geometry first, then glyphs. ui_end() fences so the caller can
   safely CPU-read or present the finished frame. */
static void rect(uint32_t fb,int x,int y,int w,int h,uint32_t color){
 if(ui_text)return;
 if(x<0){w+=x;x=0;}if(y<0){h+=y;y=0;}if(x+w>W)w=W-x;if(y+h>H)h=H-y;
 if(w<=0||h<=0)return;
 if(software){for(int row=0;row<h;row++)for(int col=0;col<w;col++)REG(fb+(unsigned)(y+row)*STRIDE+(unsigned)(x+col)*4)=color;}
 else fill_rect(fb,(uint32_t)x,(uint32_t)y,(uint32_t)w,(uint32_t)h,color);
}
static uint32_t blend(uint32_t fg,uint32_t bg){
 unsigned a=fg>>24,b=255-a;unsigned r=((fg>>16)&255)*a+((bg>>16)&255)*b;
 unsigned g=((fg>>8)&255)*a+((bg>>8)&255)*b,v=(fg&255)*a+(bg&255)*b;
 r=(r+(r>>8)+1)>>8;g=(g+(g>>8)+1)>>8;v=(v+(v>>8)+1)>>8;return 0xff000000u|(r<<16)|(g<<8)|v;
}
static void sprite_data(uint32_t fb,const KitSprite *s,uint32_t base,int x,int y,unsigned flip,unsigned opaque){
 if(ui_text)return;
 int sx=flip?(int)s->w-s->x-s->cw:s->x,sy=s->y,w=s->cw,h=s->ch;
 x+=sx;y+=sy;
 if(x<0){sx-=x;w+=x;x=0;}if(y<0){sy-=y;h+=y;y=0;}if(x+w>W)w=W-x;if(y+h>H)h=H-y;
 if(w<=0||h<=0)return;
 uint32_t src=base+s->offset+(unsigned)sy*s->w*4u+(unsigned)sx*4u;
 if(software){for(int row=0;row<h;row++)for(int col=0;col<w;col++){
   uint32_t fg=REG(src+(unsigned)row*s->w*4u+(unsigned)col*4u),dst=fb+(unsigned)(y+row)*STRIDE+(unsigned)(x+col)*4u;
   if(opaque||(fg>>24)==255)REG(dst)=fg;else if(fg>>24)REG(dst)=blend(fg,REG(dst));
  }
 }else blit(opaque?OP_COPY:OP_BLEND,src,fb+(unsigned)y*STRIDE+(unsigned)x*4u,(unsigned)w,(unsigned)h,s->w*4u,STRIDE,0,0,0);
}
static void sprite(uint32_t fb,unsigned id,int x,int y,unsigned flip,unsigned opaque){
 if(id<KIT_SPRITES)sprite_data(fb,&kit_sprites[id],TILES+(flip?kit_mirror_offsets[id]-kit_sprites[id].offset:0u),x,y,flip,opaque);
}
/* Cached immutable DDR textures; CPU reference evaluates the same clipped map. */
static void transformed(uint32_t fb,const uint32_t *pixels,unsigned tw,unsigned th,
 int32_t cx,int32_t cy,int32_t width,int32_t height,unsigned angle,unsigned flip,
 int32_t shear,uint32_t tint,uint32_t add,uint32_t crop){
 if(ui_text||!(tint>>24))return;
 Affine a;
 uint32_t _mk=0;if(prof_cmd)_mk=tick();
 int mk=affine_make_cropped(&a,tw,th,cx,cy,width,height,angle,flip,shear,crop);
 if(prof_cmd)make_ticks+=tick()-_mk;
 if(!mk)return;
 if(!software&&affine_present){uint32_t _sb=0;if(prof_cmd)_sb=tick();blit_affine((uint32_t)(uintptr_t)pixels,fb,&a,tint,add);if(prof_cmd)submit_ticks+=tick()-_sb;return;}
 /* Fallback on old hardware must fence geometry before CPU touches the FB. */
 if(!software){blit_fence();sync_cache();}
 for(unsigned y=0;y<a.h;y++){
  if(!(y&15u)&&render_input_service)render_input_service();
  int32_t u=a.u+(int32_t)y*a.ru,v=a.v+(int32_t)y*a.rv;
  for(unsigned x=0;x<a.w;x++,u+=a.du,v+=a.dv){
   if(u<0||v<0||(unsigned)(u>>16)>=tw||(unsigned)(v>>16)>=th)continue;
   uint32_t p=pixels[(unsigned)(v>>16)*tw+(unsigned)(u>>16)];if(!(p>>24))continue;
   p=affine_shade(p,tint,add);uint32_t dst=fb+(a.y+y)*STRIDE+(a.x+x)*4;
   if(p>>24)REG(dst)=affine_blend(p,REG(dst));
  }
 }
 if(!software)sync_cache();
}
static void visual_sprite(uint32_t fb,unsigned id,int32_t x,int32_t y,unsigned scale,unsigned angle,uint32_t tint,uint32_t add){
 const KitVisualSprite *s=&kit_visual_sprites[id];
 int32_t dx=s->cx*(int32_t)scale/256,dy=s->cy*(int32_t)scale/256;
 int32_t co=trig_cos[(angle>>1)&127],si=trig_sin[(angle>>1)&127];
 transformed(fb,kit_effect_pixels+s->offset/4,s->w,s->h,x+(dx*co-dy*si)/256,y+(dx*si+dy*co)/256,
 s->dw*(int32_t)scale/256,s->dh*(int32_t)scale/256,angle,0,0,tint,add,s->crop);
}
/* Fast path for angle 0 / scale 256 / no flip / no shear sprites (ground
   shadows, props, player shadow, slow aura). Every geometric term except the
   screen-position translation is constant per texture id, so it is computed
   once and cached; each instance only does the translate + edge clip. The math
   mirrors affine_make_cropped's angle-zero branch exactly (bit-identical). */
#define VIDCACHE 64u
/* key tags the directly mapped slot against stale .ddr_bss content; the entry
   also carries what a hit would otherwise re-read from kit_visual_sprites
   (cx/cy/offset), so a cache hit touches only this line. */
typedef struct {
 uint32_t key,offset; int32_t kx,ky,ex,ey,du,dv,ru,rv,cx,cy; uint16_t tw,th,ident,valid;
} VidGeom;
static VidGeom vidcache[VIDCACHE] __attribute__((section(".ddr_bss")));
/* Per-enemy-type records held in on-chip .bss. kit_enemy_defs/kit_sprites and
   kit_enemy_visuals are DDR rodata read once per drawn enemy (two lines for a
   body, one for a shadow); with a 4 KiB 1-way D-cache that the ring flushes
   every 16 commands, those lines are re-fetched constantly and each fetch stalls
   the producer behind the engine's streaming DDR reads. Deriving the record once
   per type (tagged, like vidcache) is exact because the three tables are const. */
#define EHOT_MAX 32u
typedef struct {
 uint32_t tag;            /* (type+1)*2654435761, 0 = empty */
 uint32_t offset,crop;    /* body: atlas byte offset and packed source crop */
 uint16_t w,h;            /* body: source dimensions in pixels */
 uint16_t shadow_sprite;  /* per-type shadow texture id */
 uint16_t pad;
 uint32_t shadow_tint;    /* per-type shadow colour, alpha in the top byte */
} EnemyHot;
static EnemyHot ehot[EHOT_MAX];
__attribute__((section(".text.hot")))
static const EnemyHot *enemy_hot(unsigned type){
 EnemyHot *h=&ehot[type&(EHOT_MAX-1u)];
 uint32_t tag=(type+1u)*2654435761u;
 if(h->tag!=tag){
  const KitEnemyDef *d=&kit_enemy_defs[type];
  const KitSprite *s=&kit_sprites[d->sprite];
  const KitEnemyVisual *v=&kit_enemy_visuals[type];
  h->tag=tag;h->offset=s->offset;h->crop=AFFINE_CROP(s->x,s->y,s->cw,s->ch);
  h->w=s->w;h->h=s->h;h->shadow_sprite=v->shadow_sprite;h->shadow_tint=v->shadow;
 }
 return h;
}
uint32_t vid_fast __attribute__((section(".ddr_bss")))=1;  /* '?' toggles the geometry cache for A/B */
uint32_t sort_kc __attribute__((section(".ddr_bss")));      /* ']' toggles cached radix keys for A/B */
uint32_t hud_glyphs  __attribute__((section(".ddr_bss")));  /* diag: GPU glyph commands per phase */
uint32_t hud_skiptext __attribute__((section(".ddr_bss"))); /* '@' diag: drop every GPU glyph (HUD cost upper bound) */
static void visual_identity(uint32_t fb,unsigned id,int32_t x,int32_t y,uint32_t tint){
 if(!(tint>>24))return;
 if(software||!affine_present||!vid_fast){visual_sprite(fb,id,x,y,256,0,tint,0);return;}
 VidGeom *g=&vidcache[id&(VIDCACHE-1u)];
 uint32_t gk=(id+1u)^0x56495649u;  /* high-entropy tag: .ddr_bss is NOLOAD/unzeroed */
 if(g->key!=gk){
  /* Miss only: read the const sprite record and derive the per-texture geometry.
     Every later instance hits, so the rodata line is touched once per texture
     instead of once per shadow/prop; an invalid record caches valid=0 and is
     not re-validated either. */
  const KitVisualSprite *s=&kit_visual_sprites[id];
  unsigned tw=s->w,th=s->h; int32_t width=s->dw,height=s->dh,crop=s->crop;
  g->key=gk; g->valid=0;
  if(!tw||!th||tw>64||th>64||width<256||height<256||width>640*256||height>640*256)return;
  int32_t a= width==(int32_t)(tw*256)?256:width/(int32_t)tw;
  int32_t d= height==(int32_t)(th*256)?256:height/(int32_t)th;
  if(!a||!d)return;
  unsigned sx=crop&255u,sy=(crop>>8)&255u,cw=(crop>>16)&255u,ch=crop>>24;
  if(!cw||!ch||sx+cw>tw||sy+ch>th)return;
  int32_t ox=(int32_t)(sx*2+cw)-(int32_t)tw,oy=(int32_t)(sy*2+ch)-(int32_t)th;
  int32_t ax=a<0?-a:a, dd=d<0?-d:d;
  int32_t ex=(ax*(int32_t)cw+1)/2,ey=(dd*(int32_t)ch+1)/2;
  if((cw!=tw||ch!=th)&&(ax!=256||dd!=256)){ex+=256;ey+=256;}
  int32_t du,dv,ru,rv,ident=0;
  if(identity_fast&&a==256&&d==256){du=65536;dv=0;ru=0;rv=65536;ident=1;}
  else {du=16777216/a;dv=0;ru=0;rv=16777216/d;}
  g->kx=a*ox/2;g->ky=d*oy/2;g->ex=ex;g->ey=ey;
  g->du=du;g->dv=dv;g->ru=ru;g->rv=rv;g->tw=tw;g->th=th;g->ident=ident;
  g->cx=s->cx;g->cy=s->cy;g->offset=s->offset;g->valid=1;
 }
 if(!g->valid)return;
 int32_t cx2=x+g->cx,cy2=y+g->cy;
 int32_t bx=cx2+g->kx,by=cy2+g->ky;
 int32_t x0=(bx-g->ex)>>8,y0=(by-g->ey)>>8,x1=(bx+g->ex+255)>>8,y1=(by+g->ey+255)>>8;
 if(x0<0)x0=0;
 if(y0<0)y0=0;
 if(x1>W)x1=W;
 if(y1>H)y1=H;
 if(x1<=x0||y1<=y0)return;
 int32_t dx=x0*256+128-cx2,dy=y0*256+128-cy2;
 Affine a;
 /* *256, not <<8: dx/dy are negative for sprites whose ink starts left of or
    above the centre, and shifting a negative value is undefined (UBSan). */
 if(g->ident){ a.u=dx*256+(int32_t)g->tw*32768; a.v=dy*256+(int32_t)g->th*32768; }
 else { a.u=(int32_t)(((int64_t)dx*g->du)>>8)+(int32_t)g->tw*32768;
        a.v=(int32_t)(((int64_t)dy*g->rv)>>8)+(int32_t)g->th*32768; }
 a.du=g->du;a.dv=g->dv;a.ru=g->ru;a.rv=g->rv;
 a.x=(uint16_t)x0;a.y=(uint16_t)y0;a.w=(uint16_t)(x1-x0);a.h=(uint16_t)(y1-y0);
 a.tw=g->tw;a.th=g->th;
 uint32_t _sb=0;if(prof_cmd)_sb=tick();
 blit_affine((uint32_t)(uintptr_t)(kit_effect_pixels+g->offset/4u),fb,&a,tint,0);
 if(prof_cmd)submit_ticks+=tick()-_sb;
}
static void shadow_sprite(uint32_t fb,unsigned type,int32_t x,int32_t y,unsigned alpha){
 const EnemyHot *h=enemy_hot(type);
 visual_identity(fb,h->shadow_sprite,x,y,(alpha<<24)|(h->shadow_tint&0xffffffu));
}
/* Unscaled, unrotated enemy bodies are the most common sprite. Build the exact
   angle-zero/cropped matrix from the per-type record instead of re-running the
   generic transform derivation for every visible enemy.  The formula is the
   identity branch of affine_make_cropped: same shifts, clip and source origin. */
/* kit op9 v2 */
#define SPB_BASE 0xF8100900u
extern void sp_draw_cell(int cell,int x,int y,uint32_t tint,uint32_t add,int ang,int flip) __attribute__((weak));
extern uint32_t sp_cell_owner __attribute__((weak));
uint32_t g_sp_kit __attribute__((section(".ddr_bss")));  /* '2' A/B：1=op9，0=旧 blit_affine；gc_run_kit 显式置 0（实测 op9 在该风暴负载更慢） */
uint32_t g_sp_full __attribute__((section(".ddr_bss")));  /* '3' A/B：1=全纹理盒（crop 前行为，量流量刀用） */
static void sp_kit_frame(uint32_t fb){
  extern uint32_t affine_uncached,row_pipeline,background_pipeline,read_pipe2,write_pipe2,dual_sample,burst_cap,bg_eager;
  if(&sp_cell_owner&&sp_cell_owner!=2){ int t;
    for(t=0;t<28;t++){ const EnemyHot* hh=enemy_hot(t);
      REG(SPB_BASE+0x10)=t;
      REG(SPB_BASE+0x14)=(uint32_t)(uintptr_t)(kit_atlas+hh->offset/4u);
      REG(SPB_BASE+0x18)=((uint32_t)hh->h<<16)|(uint16_t)hh->w;
      REG(SPB_BASE+0x1c)=((uint32_t)(hh->h/2u)<<16)|(uint16_t)(hh->w/2u);  /* 锚点（raw=1 不用，语义留 raw=0） */
      REG(SPB_BASE+0x34)=g_sp_full?(((uint32_t)hh->h<<24)|((uint32_t)hh->w<<16)):hh->crop; }   /* crop 盒 {ch,cw,sy0,sx0}，RTL 直接推导盒 */
    if(&sp_cell_owner)sp_cell_owner=2; }
  { uint32_t flags=(affine_uncached?256u:0u)|(row_pipeline?0u:512u)|(background_pipeline?0u:1024u)
      |(read_pipe2?2048u:0u)|(write_pipe2?4096u:0u)|(dual_sample?8192u:0u)|(bg_eager?16384u:0u);
    /* 配置寄存器每帧一次（fb 换缓冲才重写）：每体 4 次 APB 写是纯浪费。 */
    static uint32_t sp_last_fb; static uint32_t sp_last_flags;
    if(fb!=sp_last_fb||flags!=sp_last_flags){
      REG(SPB_BASE+0x40)=fb; REG(SPB_BASE+0x44)=flags; REG(SPB_BASE+0x48)=burst_cap;
      REG(SPB_BASE+0x4c)=((uint32_t)W<<16);
      sp_last_fb=fb; sp_last_flags=flags;
    } }
}
static void sp_kit_body(uint32_t fb,const EnemyHot* hh,int32_t x,int32_t y,unsigned flip,uint32_t tint,uint32_t add){
  sp_kit_frame(fb);
  sp_draw_cell((int)(hh-enemy_hot(0)),(int)((x+128)>>8),(int)((y+128)>>8),
               tint,add,0,(int)flip);
}

__attribute__((noinline,section(".text.ddr"))) static void enemy_identity(uint32_t fb,const EnemyHot *h,int32_t x,int32_t y,
 unsigned flip,int32_t shear,uint32_t tint,uint32_t add){
 if(software||!affine_present||!identity_fast||!h->w||!h->h||h->w>64||h->h>64||shear!=0){
  transformed(fb,kit_atlas+h->offset/4,h->w,h->h,x,y,h->w*KQ,h->h*KQ,0,flip,shear,tint,add,h->crop);
  return;
 }
 if(g_sp_kit&&sp_draw_cell){ sp_kit_body(fb,h,x,y,flip,tint,add); return; }
 Affine out;
 unsigned sx=h->crop&255u,sy=(h->crop>>8)&255u,cw=(h->crop>>16)&255u,ch=h->crop>>24;
 if(!cw||!ch||sx+cw>h->w||sy+ch>h->h)return;
 int32_t a=flip?-256:256,ox=(int32_t)(sx*2u+cw)-(int32_t)h->w,
         oy=(int32_t)(sy*2u+ch)-(int32_t)h->h;
 int32_t bx=x+a*ox/2,by=y+128*oy;
 int32_t ex=(256*(int32_t)cw+1)/2,ey=(256*(int32_t)ch+1)/2;
 int32_t x0=(bx-ex)>>8,y0=(by-ey)>>8,x1=(bx+ex+255)>>8,y1=(by+ey+255)>>8;
 if(x0<0)x0=0;
 if(y0<0)y0=0;
 if(x1>W)x1=W;
 if(y1>H)y1=H;
 if(x1<=x0||y1<=y0)return;
 int32_t dx=x0*256+128-x,dy=y0*256+128-y;
 out.u=(flip?-dx*256:dx*256)+(int32_t)h->w*32768;
 out.v=dy*256+(int32_t)h->h*32768;
 out.du=a*256;out.dv=0;out.ru=0;out.rv=65536;
 out.x=(uint16_t)x0;out.y=(uint16_t)y0;out.w=(uint16_t)(x1-x0);out.h=(uint16_t)(y1-y0);
 out.tw=h->w;out.th=h->h;
 blit_affine((uint32_t)(uintptr_t)(kit_atlas+h->offset/4u),fb,&out,tint,add);
}
extern const uint32_t kit_player_frames[];
static void player_sprite(uint32_t fb){
 unsigned action=(kg.keys||kg.autopilot)?1u:0u,frame=(kg.frame*8u/60u)%8u;
 const uint32_t *src=kit_player_frames+(kg.character*16u+action*8u+frame)*4096u;
 transformed(fb,src,64,64,kg.x-kg.cam_x*KQ,kg.y-kg.cam_y*KQ-10*KQ,64*KQ,64*KQ,0,kg.facing,0,0xffffffffu,kit_hit_add(kg.player_hit),kit_player_crops[kg.character*16u+action*8u+frame]);
}
 /* Marker (shadow / slow-freeze aura) of one culled entity, in the order given. */
static void enemy_marker(uint32_t fb,unsigned i){
 if(i<KE_MAX){
  KEnemy *e=&kenemies[i];int32_t x=e->x-kg.cam_x*KQ,y=e->y-kg.cam_y*KQ;
  if(e->slow||e->freeze)visual_identity(fb,KIT_SLOW_VISUAL,x,y+16*KQ,0xffffffffu);
  else shadow_sprite(fb,e->type,x,y,enemy_hot(e->type)->shadow_tint>>24);
 }else{
  KDeath *d=&kdeaths[i-KE_MAX];unsigned age=18-d->life;
  if(age<9)shadow_sprite(fb,d->type,d->x-kg.cam_x*KQ,d->y-kg.cam_y*KQ,(enemy_hot(d->type)->shadow_tint>>24)*(9-age)/9);
 }
}
static void enemy_sprite(uint32_t fb,unsigned i){
 KEnemy *e=&kenemies[i];const EnemyHot *h=enemy_hot(e->type);
 int32_t x=((e->x+KQ/2)>>8)*KQ-kg.cam_x*KQ,y=((e->y+KQ/2)>>8)*KQ-kg.cam_y*KQ,bob,shear;
 kit_enemy_wobble(e->type,kenemy_phase[i]>>8,&bob,&shear);
 enemy_identity(fb,h,x,y+bob,kenemy_facing[i],shear,e->burn?0xffff0000u:0xffffffffu,kit_hit_add(e->hit));
}
static void death_sprite(uint32_t fb,unsigned i){
 KDeath *d=&kdeaths[i];const KitEnemyVisual *e=&kit_enemy_visuals[d->type];unsigned age=18-d->life;
 int32_t x=((d->x+KQ/2)>>8)*KQ-kg.cam_x*KQ,y=((d->y+KQ/2)>>8)*KQ-kg.cam_y*KQ,bob,shear;kit_enemy_wobble(d->type,d->phase>>8,&bob,&shear);
 const KitVisualSprite *s=&kit_visual_sprites[e->death+age];
 transformed(fb,kit_effect_pixels+s->offset/4,s->w,s->h,x,y+bob,s->dw,s->dh,0,d->flip,shear,0xffffffffu,0,s->crop);
}
static void trails(uint32_t fb){
 for(unsigned i=0;i<KP_PLAYER_MAX;i++){
  KTrail *t=&ktrails[i];if(t->count<2||t->skill>=9)continue;
  unsigned duration=kit_trail_duration(t->skill);if(!duration)continue;
  unsigned newest=(t->head+KTRAIL_POINTS-1)%KTRAIL_POINTS;
  if(kg.frame-t->point[newest].frame>=duration)continue;
  unsigned step=(duration+KTRAIL_MAX_SEGMENTS)/(KTRAIL_MAX_SEGMENTS+1);
  const KitVisualSprite *s=&kit_visual_sprites[kit_skill_visuals[t->skill].sprite];
  /* Oldest first; all stamps use the actual sprite, cast scale and historical
     orientation. No elongated line connects a turn or an orbit relocation. */
  for(unsigned segment=KTRAIL_MAX_SEGMENTS;segment;segment--){
   unsigned back=segment*step;if(back>=t->count)continue;
   KTrailPoint *p=&t->point[(newest+KTRAIL_POINTS-back)%KTRAIL_POINTS];
   unsigned age=kg.frame-p->frame,scale=kit_trail_scale(t->skill,t->scale,age);
   if(!scale)continue;
   int32_t x=p->x-kg.cam_x*KQ,y=p->y-kg.cam_y*KQ;
   int32_t extent=(s->dw+s->dh)*(int32_t)scale/512+KQ;
   if(x< -extent||x>W*KQ+extent||y<KPLAY_TOP*KQ-extent||y>H*KQ+extent)continue;
   unsigned alpha=kit_trail_color(t->skill,t->evolved,age)>>24;
   uint32_t rgb=t->evolved&&t->skill==KS_CIRCULARMOTION?0xffff00u:t->evolved&&t->skill==KS_BOUNCING?0xff8080u:0xffffffu;
   visual_sprite(fb,kit_skill_visuals[t->skill].sprite,x,y,scale,p->angle,(alpha<<24)|rgb,0);
  }
 }
}
static void lightning_sprite(uint32_t fb,int32_t x,int32_t y,unsigned scale,uint32_t tint){
 const KitVisualSprite *s=&kit_visual_sprites[kit_skill_visuals[KS_RANDOM].sprite];
 Affine base,part;
 if(!affine_make_cropped(&base,s->w,s->h,x+s->cx*(int32_t)scale/256,y+s->cy*(int32_t)scale/256,
   s->dw*(int32_t)scale/256,s->dh*(int32_t)scale/256,0,0,0,s->crop))return;
 /* The source bolt is sparse and very tall. Partition the existing inverse
    map into disjoint strips, preserving every sampled nonzero pixel exactly. */
 for(unsigned band=0;band<16;band++)if(affine_slice(&part,&base,kit_lightning_spans[band][0],band*4,kit_lightning_spans[band][1],band*4+4))
  blit_affine((uint32_t)(uintptr_t)(kit_effect_pixels+s->offset/4),fb,&part,tint,0);
}
static void projectile_sprite(uint32_t fb,KProjectile *p){
 int32_t x=p->x-kg.cam_x*KQ,y=p->y-kg.cam_y*KQ;
 if(p->skill==9){const KitSprite *s=&kit_sprites[p->sprite];transformed(fb,kit_atlas+s->offset/4,s->w,s->h,x,y,s->w*KQ,s->h*KQ,affine_angle(p->vx,p->vy),0,0,0xffffffffu,0,AFFINE_CROP(s->x,s->y,s->cw,s->ch));return;}
 const KitSkillVisual *v=&kit_skill_visuals[p->skill];unsigned angle=kit_projectile_angle(p),scale=p->visual_scale;uint32_t tint=0xffffffffu;
 if(p->evolved){if(p->skill==KS_BOUNCING)tint=0xffff8080u;if(p->skill==KS_TONEAREST)tint=0xffff0000u;if(p->skill==KS_CIRCULARMOTION)tint=0xffffff00u;}
 if(p->skill==KS_RANDOM){scale=kit_demo_mode==1?p->visual_scale:256;tint=(p->life*255u/30u)<<24|0xffffffu;
  if(!software&&affine_present&&lightning_slices){lightning_sprite(fb,x,y,scale,tint);return;}}
 /* The standalone screenshot scene keeps large-area spells translucent so
    the player and pursuing enemies remain visible. Geometry/damage unchanged. */
 if(kit_demo_mode==8){const KitVisualSprite *s=&kit_visual_sprites[v->sprite];
  if(((unsigned)s->dw*scale>160u*256u*256u||(unsigned)s->dh*scale>160u*256u*256u)&&(tint>>24)>96u)
   tint=(tint&0xffffffu)|0x60000000u;
 }
 if(p->skill==KS_INSIDESCOPE)tint=0x48ff4040u;
 if(p->skill==KS_CHAIN&&!kit_demo_mode)scale=256; /* Source Chain cast does not modify Area. */
 visual_sprite(fb,v->sprite,x,y,scale,angle,tint,0);
}
static int32_t entity_y(unsigned id){return id<KE_MAX?kenemies[id].y:kdeaths[id-KE_MAX].y;}
static void world_sprite(uint32_t fb,unsigned id,int32_t x,int32_t y,unsigned flip){
 const KitSprite *s=&kit_sprites[id];sprite(fb,id,x/KQ-kg.cam_x-s->w/2,y/KQ-kg.cam_y-s->h/2,flip,0);
}
static void drop_sprite(uint32_t fb,const KDrop *d){
 unsigned id=kit_pickup_sprites[d->type];
 if(!software&&affine_present&&gem_cache&&d->type<2){
  const KitSprite *s=&kit_sprites[id];
  /* XP only translates on the integer grid: preserve the legacy clipping and
     form its identity map directly, without the general matrix calculations. */
  int x=d->x/KQ-kg.cam_x-s->w/2,y=d->y/KQ-kg.cam_y-s->h/2;
  int sx=s->x,sy=s->y,w=s->cw,h=s->ch;x+=sx;y+=sy;
  if(x<0){sx-=x;w+=x;x=0;}if(y<0){sy-=y;h+=y;y=0;}
  if(x+w>W)w=W-x;
  if(y+h>H)h=H-y;
  if(w<=0||h<=0)return;
  Affine a={.u=sx*65536+32768,.v=sy*65536+32768,.du=65536,.dv=0,.ru=0,.rv=65536,
   .x=(uint16_t)x,.y=(uint16_t)y,.w=(uint16_t)w,.h=(uint16_t)h,.tw=s->w,.th=s->h};
  blit_affine((uint32_t)(uintptr_t)(kit_atlas+s->offset/4),fb,&a,0xffffffffu,0);
 }else world_sprite(fb,id,d->x,d->y,0);
}
static uint32_t map_bright(uint32_t p){
 uint32_t out=p&0xff000000u;for(unsigned c=0;c<3;c++){unsigned v=((p>>(c*8))&255u)*KIT_MAP_BRIGHTNESS/256u;if(v>255)v=255;out|=v<<(c*8);}return out;
}
__attribute__((section(".text.ddr.upload"))) void kit_upload(void){
 _Static_assert(KIT_TILE_BYTES<=0xa0000,"Atlas and mirrored sprites exceed DMA reservation");
 for(unsigned i=0;i<KIT_ATLAS_BYTES/4;i++)REG(TILES+i*4)=kit_atlas[i];
 for(unsigned t=0;t<KIT_SPRITES;t++){const KitSprite *s=&kit_sprites[t];
  if(kit_mirror_offsets[t]==s->offset)continue;
  for(unsigned y=0;y<s->h;y++)for(unsigned x=0;x<s->w;x++)
   REG(TILES+kit_mirror_offsets[t]+(y*s->w+x)*4)=kit_atlas[s->offset/4+y*s->w+s->w-1-x];
 }
 for(unsigned t=0;t<6;t++){const KitSprite *s=&kit_sprites[kit_terrain[t][0]];
  for(unsigned i=0;i<(unsigned)s->w*s->h;i++)REG(TILES+s->offset+i*4)=map_bright(kit_atlas[s->offset/4+i]);
 }
  /* ground 256x256 -> 16 contiguous 64x64 tiles (tile-major):
    the affine texture cache only accepts contiguous <=64x64
    sources (tex_shape_ok/tex_source_ok), and per-block tint needs
    the affine sampler, so each tile must be one contiguous 16KB. */
 for(unsigned t=0;t<16;t++)for(unsigned r=0;r<64;r++)for(unsigned c=0;c<64;c++)
  REG(GROUND_BASE+(t*4096u+r*64u+c)*4u)=
   kit_ground_palette[kit_ground_pixels[((t>>2)*64u+r)*256u+(t&3u)*64u+c]];

 sync_cache();barrier();blit_textures_changed();report("kit_atlas_bytes=",KIT_ATLAS_BYTES);
}
/* Diagnostic: accumulate engine-busy cycles completed during one world stage.
   Kept in DDR (.cold) so the per-boundary call in the hot draw loop is one call
   with a single argument; the running cursor is DDR bss, not a stack address. */
static uint32_t stage_ep __attribute__((section(".ddr_bss")));
static uint32_t stage_mk __attribute__((section(".ddr_bss")));
static uint32_t stage_bc __attribute__((section(".ddr_bss")));
__attribute__((section(".text.ddr")))
static void stage_sample(unsigned idx){
 blit_sample(); stage_eng[idx]+=eng_cycles-stage_ep; stage_ep=eng_cycles;
 /* diag: at shadow end, reuse the idle se3/se6 channels for that stage's
    geometry (make) time and the number of commands actually submitted. */
 uint32_t m=make_ticks,b=blit_cmds;
 if(idx==2){ stage_eng[3]=m-stage_mk; stage_eng[6]=b-stage_bc; }
 stage_mk=m; stage_bc=b;
}
void draw_world(uint32_t fb,int sw){
 kit_vis_enemies=kit_vis_shots=kit_vis_drops=0;
 ui_text=0;software=(unsigned)sw||force_software;tile_begin(fb,software);blit_batch_begin();blit_sample();unsigned start=eng_cycles;stage_ep=eng_cycles;unsigned ct=tick();
 /* Cached 256x256 terrain, macro-modulated (v3c) - v3d tile-grouped: the 100x100 packed world
    map (kit_ground_macro: gain byte + warm byte per 32px world block, derived
    from art/kit/ground/map_world.png by repack_kit.py) shades each 64px
    world-anchored block through the affine sampler, breaking the 256-tile
    repetition. Ground is laid out as 16 contiguous 64x64 tiles (tile-major);
    the affine texture cache only accepts contiguous <=64x64 sources, so every
    block is one tw=th=64 command with identity u0=(ux<<16)+32768, du=rv=65536
    (algebraically identical to affine_make_cropped's identity branch). Edge
    blocks clip via u0/v0 offsets and narrowed w/h. Tint = 2x2 average of the
    32px macro cells (clamped 99) to soften block boundaries; darken-only keeps
    bright attacks/pickups readable. Software reference shares the decode +
    affine_shade math with integer texel indexing (bit-exact audits). */
 {
  int ytop=software?0:44;
  int camx=(int)kg.cam_x,camy=(int)kg.cam_y;
  int tx0=camx>>6,ty0=camy>>6;
  if(tx0<0)tx0=0;
  if(ty0<0)ty0=0;
  for(unsigned want=0;want<16;want++)
  for(int ty=ty0;;ty++){
   int Y=ty*64-camy;
   if(Y>=H)break;
   int uy=0,bh=64;
   if(Y<ytop){uy=ytop-Y;bh=64-uy;Y=ytop;}
   if(Y+bh>H)bh=H-Y;
   if(bh<=0)continue;
   for(int tx=tx0;;tx++){
    int X=tx*64-camx;
    if(X>=W)break;
    int ux=0,bw=64;
    if(X<0){ux=-X;bw=64-ux;X=0;}
    if(X+bw>W)bw=W-X;
    if(bw<=0)continue;
    unsigned tile=((unsigned)tx&3u)+(((unsigned)ty&3u)<<2);
    if(tile!=want)continue;
    unsigned mx=(unsigned)tx*2,my=(unsigned)ty*2,gs=0,wm=0;
    for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++){
     unsigned cx2=mx+i,cy2=my+j;
     if(cx2>99u)cx2=99u;
     if(cy2>99u)cy2=99u;
     unsigned mm=kit_ground_macro[cy2*100u+cx2];
     gs+=(mm>>8)&255u;
     wm+=mm&255u;
    }
    gs=(gs+2u)/4u;
    wm=(wm+2u)/4u;
    int tilt=(int)((wm>=128u?wm-128u:128u-wm))*3/255; if(wm<128u)tilt=-tilt;
    unsigned base=184u+gs*72u/255u;
    int tr=(int)base+tilt,tg=(int)base,tb=(int)base-tilt;
    uint32_t tint=0xff000000u
      |((tr>256?255u:((unsigned)tr*255u)>>8)<<16)
      |((tg>256?255u:((unsigned)tg*255u)>>8)<<8)
      | (tb>256?255u:((unsigned)tb*255u)>>8);
    uint32_t src=GROUND_BASE+tile*16384u,dst=fb+(unsigned)Y*STRIDE+(unsigned)X*4;
    if(software&&render_input_service)render_input_service();
    if(software){for(unsigned r=0;r<(unsigned)bh;r++)for(unsigned c=0;c<(unsigned)bw;c++)
     REG(dst+r*STRIDE+c*4)=affine_shade(
      REG(src+((unsigned)uy+r)*64u*4u+((unsigned)ux+c)*4u),tint,0u);}
    else blit_affine_scalars(src,fb,(unsigned)X,(unsigned)Y,(unsigned)bw,(unsigned)bh,
      ((int32_t)ux<<16)+32768,((int32_t)uy<<16)+32768,65536,0,0,65536,
      ((uint32_t)64<<16)|64u,tint,0u);
    calls_bg++;
   }
  }
 }
cpu_terrain+=tick()-ct;ct=tick();
 /* Sort while the background DMA is running. Visible Q24.8 depths span less
    than 2^18 units; two stable 9-bit passes preserve exact subpixel ordering. */
 uint16_t order[KE_MAX+KDEATH_MAX],temp[KE_MAX+KDEATH_MAX],counts[512];
 uint8_t tybuf[KE_MAX+KDEATH_MAX];unsigned n=0;
 /* Cache each visible entity's 18-bit radix key once during culling; the two
    passes otherwise re-read entity_y() (a big-stride DDR .y load) 4x/entity.
    Keys ride along with id through each pass via ping-pong DDR arrays. */
 static uint32_t skey0[KE_MAX+KDEATH_MAX] __attribute__((section(".ddr_bss")));
 static uint32_t skey1[KE_MAX+KDEATH_MAX] __attribute__((section(".ddr_bss")));
 uint32_t *keys=skey0,*tkeys=skey1;
 int32_t depth_origin=(kg.cam_y-65)*KQ;
 uint32_t tc=tick();
 for(unsigned j=0;j<512;j++)counts[j]=0;   /* pass0 histogram is accumulated during culling below */
 for(unsigned i=0;i<KE_MAX;i++){
  if(!kenemies[i].alive)continue;
  int32_t ex=kenemies[i].x,ey=kenemies[i].y;
  int x=ex/KQ-kg.cam_x,y=ey/KQ-kg.cam_y;if(x< -64||x>W+64||y< -64||y>H+64)continue;
  if(x>-48&&x<KVIEW_W+48&&y>-48&&y<KVIEW_H+48)kit_vis_enemies++;
  uint32_t k=(uint32_t)(ey-depth_origin);
  tybuf[n]=kenemies[i].type;order[n]=(uint16_t)i;keys[n]=k;counts[k&511]++;n++;
 }
 uint32_t tdd=tick();cull_e+=tdd-tc;
 for(unsigned i=0;i<KDEATH_MAX;i++){
  if(!kdeaths[i].life)continue;
  int32_t ex=kdeaths[i].x,ey=kdeaths[i].y;
  int x=ex/KQ-kg.cam_x,y=ey/KQ-kg.cam_y;if(x< -64||x>W+64||y< -64||y>H+64)continue;
  uint32_t k=(uint32_t)(ey-depth_origin);
  tybuf[n]=kdeaths[i].type;order[n]=(uint16_t)(KE_MAX+i);keys[n]=k;counts[k&511]++;n++;
 }
 cull_d+=tick()-tdd;sort_cull+=tick()-tc;
 for(unsigned pass=0;pass<2;pass++){
  uint32_t tp=tick();
  if(pass==1){
   for(unsigned j=0;j<512;j++)counts[j]=0;
   for(unsigned j=0;j<n;j++){uint32_t kv=sort_kc?keys[j]:(uint32_t)(entity_y(order[j])-depth_origin);counts[(kv>>9)&511]++;}
  }
  unsigned sum=0;for(unsigned j=0;j<512;j++){unsigned count=counts[j];counts[j]=(uint16_t)sum;sum+=count;}
  for(unsigned j=0;j<n;j++){uint32_t kv=sort_kc?keys[j]:(uint32_t)(entity_y(order[j])-depth_origin);unsigned bucket=(kv>>(pass*9))&511;unsigned c=counts[bucket]++;temp[c]=order[j];tkeys[c]=kv;}
  for(unsigned j=0;j<n;j++)order[j]=temp[j];
  uint32_t *tk=keys;keys=tkeys;tkeys=tk;
  if(pass==0)sort_p0+=tick()-tp;else sort_p1+=tick()-tp;
 }
 cpu_sort+=tick()-ct;
 if(no_midfence)blit_sample();else blit_fence();cost_bg+=eng_cycles-start;start=eng_cycles;
 tile_phase(1);ct=tick();stage_sample(1);
 /* Ground effects precede every body: a neighbour's shadow must never paint
    over the player, another enemy, a prop or a pickup in crowded scenes. */
 /* Depth order: measured, moving this before the sort costs more than the
    engine idle it was meant to fill (the CPU submission then serialises with the
    ring back-pressure instead of overlapping the sort). */
 {extern void rr_perf_snap1(void)__attribute__((weak));if(rr_perf_snap1)rr_perf_snap1();}
 unsigned t_marker=tick();
 /* Blood aura is a translucent ground layer. Concurrent casts share the same
    player center; render their union once instead of accumulating opacity.
    Projectile instances retain their original independent damage/lifetimes. */
 KProjectile *blood_aura=0;
 for(unsigned i=0;i<KP_PLAYER_MAX;i++)if(kprojectiles[i].alive&&kprojectiles[i].skill==KS_INSIDESCOPE)
  if(!blood_aura||kprojectiles[i].visual_scale>blood_aura->visual_scale)blood_aura=&kprojectiles[i];
 if(blood_aura)projectile_sprite(fb,blood_aura);
 /* v3e shadow type-grouped: 按敌人类型分组绘制阴影（纹理缓存小槽 28 类轮踢）。
    同型内保持深度序；阴影暗叠暗的混合次序变化肉眼不可辨，软硬参考同序。 */
 /* Stable type bucket: same order as the old 28 passes (type ascending,
    depth order inside each type), but O(N) instead of 28*N reads. */
 {uint16_t type_pos[28];unsigned type_count[28];
  for(unsigned t=0;t<28;t++)type_count[t]=0;
  for(unsigned k=0;k<n;k++)type_count[tybuf[k]]++;
  unsigned sum=0;
  for(unsigned t=0;t<28;t++){type_pos[t]=(uint16_t)sum;sum+=type_count[t];}
  for(unsigned k=0;k<n;k++){unsigned t=tybuf[k];temp[type_pos[t]++]=order[k];}
  for(unsigned k=0;k<n;k++)enemy_marker(fb,temp[k]);
 }
 diag_enemy_marker_us+=tick()-t_marker;
 visual_identity(fb,kit_player_shadows[kg.character],kg.x-kg.cam_x*KQ,kg.y-kg.cam_y*KQ,0xc4000000u);
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive||kprops[i].fade){
  KProp *p=&kprops[i];unsigned alpha=p->alive?196:p->fade*196u/21u;
  visual_identity(fb,KIT_PROP_SHADOW,p->x-kg.cam_x*KQ,p->y-kg.cam_y*KQ,alpha<<24);
 }
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive||kprops[i].fade){
  KProp *p=&kprops[i];unsigned age=p->alive?0:21-p->fade;
  if(p->alive||age<18)visual_identity(fb,p->alive?KIT_PROP_BASE:KIT_PROP_DEATH+age,p->x-kg.cam_x*KQ,p->y-kg.cam_y*KQ,0xffffffffu);
 }
 for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive){
  int x=kdrops[i].x/KQ-kg.cam_x,y=kdrops[i].y/KQ-kg.cam_y;
  if(x>-24&&x<KVIEW_W+24&&y>-24&&y<KVIEW_H+24)kit_vis_drops++;
  drop_sprite(fb,&kdrops[i]);
 }
 cpu_shadow+=tick()-ct;stage_sample(2);
 {extern void rr_perf_accum1(void)__attribute__((weak));if(rr_perf_accum1)rr_perf_accum1();}
 /* Low-opacity trails stay behind the combatants so silhouettes remain clear. */
 extern uint32_t trail_ticks;unsigned trail_start=tick();trails(fb);trail_ticks+=tick()-trail_start;
 {extern void rr_perf_snap2(void)__attribute__((weak));if(rr_perf_snap2)rr_perf_snap2();}
 unsigned player_drawn=0;ct=tick();
 unsigned enemy_count_visible=0;
 for(unsigned k=0;k<n;k++){
  unsigned i=order[k];if(!player_drawn&&entity_y(i)>kg.y){player_sprite(fb);player_drawn=1;}
  if(i<KE_MAX){enemy_sprite(fb,i);enemy_count_visible++;}else death_sprite(fb,i-KE_MAX);
  calls_enemy++;
 }
 if(!player_drawn)player_sprite(fb);
 {extern void rr_perf_accum2(void)__attribute__((weak));if(rr_perf_accum2)rr_perf_accum2();}
 unsigned cpu_enemy_render=tick()-ct;
 diag_enemy_render_us+=cpu_enemy_render;
 diag_enemy_visible_sum+=enemy_count_visible;
 diag_frames++;
 cpu_body+=cpu_enemy_render;stage_sample(4);
 if(no_midfence)blit_sample();else blit_fence();cost_enemy+=eng_cycles-start;start=eng_cycles;
 tile_phase(2);ct=tick();
 for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive){
  int x=kprojectiles[i].x/KQ-kg.cam_x,y=kprojectiles[i].y/KQ-kg.cam_y;
  if(x>-32&&x<KVIEW_W+32&&y>-32&&y<KVIEW_H+32)kit_vis_shots++;
  if(kprojectiles[i].skill!=KS_INSIDESCOPE)projectile_sprite(fb,&kprojectiles[i]);
  calls_copy++;
 }
 for(unsigned i=0;i<KFX_MAX;i++)if(keffects[i].life&&keffects[i].sprite!=0xffff)world_sprite(fb,keffects[i].sprite,keffects[i].x,keffects[i].y,0);
 if(kit_demo_mode==8)player_sprite(fb); /* Keep the stationary hero legible. */
 if(kit_demo_mode==7){
  /* High-level demo layer: magenta background + alpha edges, drawn with the
     hardware BLEND path.  KEY off leaves the magenta boxes visible. */
  for(unsigned i=0;i<KIT_STORM_KEY_COUNT;i++){
   int x=kit_storm_key_x[i],y=kit_storm_key_y[i];
   if(x<0||y<KPLAY_TOP||x+64>W||y+64>H)continue;
   if(software){
    for(unsigned yy=0;yy<64;yy++)for(unsigned xx=0;xx<64;xx++){
     uint32_t fg=REG(KIT_STORM_KEY_TEX+((yy*64u+xx)*4u));
     if(kit_storm_key_on&&(fg&0xffffffu)==0x00ff00ffu)continue;
     uint32_t dst=fb+((unsigned)(y+yy))*STRIDE+((unsigned)(x+xx))*4u;
     REG(dst)=affine_blend(fg,REG(dst));
    }
   }else{
    blit(OP_BLEND,KIT_STORM_KEY_TEX,fb+(unsigned)y*STRIDE+(unsigned)x*4u,64,64,256,STRIDE,
         0u,0x00ff00ffu,kit_storm_key_on?1u:0u);
   }
  }
 }
 cpu_projfx+=tick()-ct;
 unsigned f0=0;
 /* Leave the batch open across the HUD whenever the text is drawn by the engine:
    the HUD's glyph commands then queue behind the world's tail, so the CPU time
    the HUD needs overlaps engine work instead of starting after a full drain.
    A CPU-drawn frame still needs the drain before it touches framebuffer pixels. */
 if(no_midfence&&!software){blit_sample();}
 else{f0=tick();blit_batch_end();cpu_fence+=tick()-f0;}
 stage_sample(5);cost_copy+=eng_cycles-start;
 tile_end();
}
static void panel(uint32_t fb,int x,int y,int w,int h){rect(fb,x,y,w,h,0xff151b26u);rect(fb,x,y,w,2,0xffb69557u);rect(fb,x,y+h-2,w,2,0xffb69557u);}
static void label(uint32_t fb,int x,int y,const char *s){if(kit_demo_mode==8)draw_text_raw(fb,(unsigned)x,(unsigned)y,s,0xfff2ead9u);else draw_text(fb,(unsigned)x,(unsigned)y,s,0xfff2ead9u);}
static void num(uint32_t fb,int x,int y,unsigned value){draw_num(fb,(unsigned)x,(unsigned)y,value,0xffffffffu);}
static void hud_decimal(uint32_t fb,int x,int y,unsigned hundredths){
 unsigned whole=hundredths/100u;num(fb,x,y,whole);
 unsigned digits=whole>=1000?4u:whole>=100?3u:whole>=10?2u:1u;
 char tail[4]={'.',(char)('0'+hundredths/10u%10u),(char)('0'+hundredths%10u),0};
 label(fb,x+(int)digits*9,y,tail);
}
static void showcase_hud(uint32_t fb,unsigned elems){
 rect(fb,0,0,W,44,0xff0b1018u);rect(fb,0,H-36,W,36,0xff0b1018u);
 label(fb,8,3,"SURVIVORS  MAX BUILD");
 label(fb,232,3,"WALL");num(fb,272,3,(unsigned)(kit_showcase.elapsed/100000000u));label(fb,296,3,"S");
 label(fb,344,3,"GAME");num(fb,384,3,kg.frame/60u);label(fb,416,3,"S");
 label(fb,464,3,kit_showcase.done?"60S CAPTURE":"LIVE COMBAT");
 label(fb,8,13,"HP");num(fb,32,13,(unsigned)kg.hp);label(fb,64,13,"/");num(fb,72,13,(unsigned)kg.maxhp);
 label(fb,120,13,"LV");num(fb,144,13,kg.level);
 label(fb,200,13,"KILLS");num(fb,248,13,kg.kills);label(fb,344,13,"COINS");num(fb,392,13,kg.gold);
 label(fb,488,13,"XP");num(fb,512,13,kg.xp);
 label(fb,8,23,"ENEMIES");num(fb,72,23,kg.alive_enemies);
 label(fb,128,23,"SHOTS");num(fb,176,23,kg.alive_shots);
 label(fb,232,23,"DROPS");num(fb,280,23,kg.alive_drops);
 label(fb,336,23,"VISIBLE");num(fb,400,23,elems);
 label(fb,464,23,"PICKUPS");num(fb,528,23,kg.collected);
 label(fb,8,32,"FPS");hud_decimal(fb,40,32,kit_showcase.fps100);
 label(fb,120,32,"WORK");hud_decimal(fb,160,32,kit_showcase.work/1000u);
 label(fb,240,32,"ENG");hud_decimal(fb,272,32,kit_showcase.engine/1000u);
 label(fb,352,32,"MISS");num(fb,392,32,kit_showcase.missed);
 label(fb,464,32,"UF");num(fb,488,32,kit_showcase.underflow);
 label(fb,544,32,"AXI");num(fb,576,32,kit_showcase.axi);
 label(fb,8,H-35,"WEAPONS 9/9 MAX EVOLVED   PASSIVES 14/14 MAX   AUTO LOOT   GOD ON");
 for(unsigned i=0;i<23;i++){
  unsigned id=i<9?kit_attacks[i].icon:kit_attributes[i-9].icon;
  const KitSprite *s=&kit_sprites[id];
  transformed(fb,(const uint32_t *)(uintptr_t)(TILES+s->offset),s->w,s->h,
    (int32_t)(18+i*27)*KQ,(H-13)*KQ,20*KQ,20*KQ,0,0,0,0xffffffffu,0,AFFINE_CROP(0,0,s->w,s->h));
 }
}
__attribute__((section(".text.ddr"))) static void interface(uint32_t fb,unsigned hf,unsigned sf,unsigned mode,unsigned elems){
 if(kit_demo_mode==8){showcase_hud(fb,elems);return;}
 if(kit_demo_mode==7){
  rect(fb,0,0,W,44,0xff0b1018u);
  label(fb,8,5,"SPRITE STORM");
  label(fb,120,5,"N");num(fb,136,5,kit_storm_n);
  label(fb,176,5,"ON");num(fb,200,5,elems);
  label(fb,240,5,"MAX60");num(fb,288,5,kit_storm_max[mode?1:0]);
  label(fb,328,5,"FAIL");num(fb,364,5,kit_storm_fail);
  label(fb,404,5,kit_storm_scan?"SCANNING":(kit_trial_active?"MEASURE":(kit_storm_fail?"DONE":"IDLE")));
  label(fb,8,21,"HWx100");num(fb,72,21,kit_trial_fps_x100[0]);
  label(fb,128,21,"SWx100");num(fb,192,21,kit_trial_fps_x100[1]);
  label(fb,216,21,"BACKEND");label(fb,288,21,mode?"SOFT":"ENGINE");
  label(fb,360,21,"KEY");label(fb,392,21,kit_storm_key_on?"ON":"OFF");
  label(fb,432,21,kit_trial_frozen?"FROZEN":"LIVE");
  rect(fb,0,40,W,3,0xff283643u);
  rect(fb,0,H-16,W,16,0xff0b1018u);
  if(kit_trial_game){
   label(fb,8,H-14,"DODGE / COLLECT  HP");num(fb,176,H-14,kit_trial_hp);
   label(fb,216,H-14,"SCORE");num(fb,270,H-14,kit_trial_score);
   label(fb,328,H-14,"HITS");num(fb,374,H-14,kit_trial_hits);
   label(fb,432,H-14,"6 MODE  T CPU/HW");
  }else label(fb,8,H-14,"WASD MOVE  6 GAME  7 KEY  T CPU/HW  0 EXIT  5 SCAN");
  return;
 }
 rect(fb,0,0,W,44,0xff0b1018u);
 label(fb,8,5,"HP");num(fb,43,5,(unsigned)kg.hp);label(fb,94,5,"LV");num(fb,130,5,kg.level);
 label(fb,178,5,"KILLS");num(fb,214,5,kg.kills);label(fb,273,5,"COINS");num(fb,310,5,kg.gold);
 label(fb,397,5,"HW");num(fb,433,5,hf);label(fb,483,5,"SW");num(fb,519,5,sf);label(fb,570,5,mode?"CPU":"FPGA");
 rect(fb,8,20,100,5,0xff61282cu);if(kg.maxhp)rect(fb,8,20,kg.hp*100/kg.maxhp,5,0xfff06363u);
 unsigned sec=kg.frame/60,minutes=sec/60,digits=2;
 for(unsigned n=minutes;n>=100;n/=10)digits++;
 if(minutes<10)label(fb,270,21,"0");
 num(fb,minutes<10?278:270,21,minutes);
 char seconds[4]={':',(char)('0'+sec/10%6),(char)('0'+sec%10),0};label(fb,270+(int)digits*8,21,seconds);
 label(fb,121,21,"ENEMY LEVEL");num(fb,189,21,kg.enemy_tier+1);
 if(kg.frame>=kg.endless_start)label(fb,360,21,"ENDLESS");
 label(fb,434,21,"ON SCREEN");num(fb,478,21,elems);
 rect(fb,0,40,W,3,0xff283643u);if(kg.xp_need)rect(fb,0,40,(int)((kg.xp<kg.xp_need?kg.xp:kg.xp_need)*W/kg.xp_need),3,0xff65bedau);
 unsigned x=10;for(unsigned i=0;i<9;i++)if(kg.active_level[i]){sprite(fb,kit_attacks[i].icon,(int)x,H-34,0,0);if(kg.evolved[i])rect(fb,(int)x,H-2,32,2,0xffffdf60u);x+=35;}
 x=420;for(unsigned i=0;i<14;i++)if(kg.passive_level[i]){sprite(fb,kit_attributes[i].icon,(int)x,H-34,0,0);x+=35;}
 if(kg.scene==K_MAIN){panel(fb,74,64,492,222);label(fb,232,83,"SURVIVORS ROGUELIKE KIT");label(fb,270,108,"VERSION 1.7");
  const char *items[]={"START RUN","POWER UPS","SELECT STAGE"};for(unsigned i=0;i<3;i++){int y=147+(int)i*36;if(i==kg.selection)rect(fb,196,y-7,250,26,0xff354356u);label(fb,218,y,items[i]);}
  label(fb,110,304,"WASD/STICK SELECT   F/A CONFIRM   Q/START BACK TO HUB");
 }else if(kg.scene==K_CHARACTER){panel(fb,28,53,584,251);label(fb,192,67,"SELECT CHARACTER");
  for(unsigned i=0;i<3;i++){int cx=45+(int)i*192;if(i==kg.selection)rect(fb,cx,90,168,194,0xff354356u);sprite(fb,kit_players[i].portrait,cx+52,98,0,0);label(fb,cx+35,205,kit_players[i].name);sprite(fb,kit_attacks[kit_players[i].skill].icon,cx+68,226,0,0);
   if(!(ksave.unlocked&(1u<<i))){num(fb,cx+25,272,kit_players[i].price);label(fb,cx+63,272,"COINS");}}
 }else if(kg.scene==K_STAGE){panel(fb,60,65,520,219);label(fb,205,81,"SELECT STAGE");for(unsigned i=0;i<2;i++){int cx=90+(int)i*252;if(i==kg.selection)rect(fb,cx,119,220,124,0xff354356u);label(fb,cx+34,138,i?"SECOND LEVEL":"FIRST LEVEL");label(fb,cx+38,175,"GRASSLAND");label(fb,cx+20,203,"ENDLESS SURVIVAL");}label(fb,225,263,"BOTH SOURCE ENTRIES USE THE SAME MAP");
 }else if(kg.scene==K_POWER){panel(fb,23,46,594,286);label(fb,196,58,"PERMANENT POWER UPS");label(fb,411,77,"GOLD");num(fb,466,77,ksave.gold);
  for(unsigned i=0;i<14;i++){int cx=40+(int)(i%2)*294,y=102+(int)(i/2)*28;if(i==kg.selection)rect(fb,cx-3,y-4,280,25,0xff354356u);label(fb,cx,y,kit_attributes[i].name);num(fb,cx+150,y,ksave.level[i]);if(ksave.level[i]<kit_powers[i].max_level)num(fb,cx+205,y,kit_powers[i].cost[ksave.level[i]]);else label(fb,cx+205,y,"MAX");}
 }else if(kg.scene==K_DRAFT){panel(fb,24,88,592,200);label(fb,227,102,"CHOOSE AN UPGRADE");
  for(unsigned i=0;i<3;i++){int cx=40+(int)i*195;if(i==kg.selection)rect(fb,cx,130,178,135,0xff354356u);sprite(fb,kit_offer_icon(kg.offers[i]),cx+69,145,0,0);label(fb,cx+9,192,kit_offer_name(kg.offers[i]));if(kg.offers[i]<23){label(fb,cx+18,223,"LEVEL");num(fb,cx+81,223,kit_offer_level(kg.offers[i])+1);}}
 }else if(kg.scene==K_CHEST){panel(fb,92,76,456,224);label(fb,231,92,"TREASURE");for(unsigned i=0;i<kg.offer_count;i++){unsigned id=kg.offers[i];int y=119+(int)i*30;sprite(fb,kit_offer_icon(id),116,y-7,0,0);label(fb,160,y,kit_offer_name(id));if(id<9&&kg.active_level[id]==11)label(fb,365,y,"EVOLVE");}label(fb,171,282,"F/A CLAIM ALL REWARDS");
 }else if(kg.scene==K_PAUSE||kg.scene==K_QUIT){panel(fb,142,92,356,178);label(fb,245,108,kg.scene==K_PAUSE?"PAUSED":"END THIS RUN");
  const char *items[2]={kg.scene==K_PAUSE?"RESUME RUN":"CANCEL",kg.scene==K_PAUSE?"RETURN TO MAIN MENU":"CONFIRM END RUN"};
  for(unsigned i=0;i<2;i++){int y=145+(int)i*36;if(kg.selection==i)rect(fb,160,y-4,320,28,0xff354356u);label(fb,191,y,items[i]);}
  label(fb,140,236,kg.scene==K_PAUSE?"Q/START RESUME   F/A CONFIRM   STICK SELECT":"SELECT: CANCEL / CONFIRM END RUN (F/A)");label(fb,140,254,kg.scene==K_PAUSE?"HUB: PICK ITEM 2, A TWICE, THEN START":"HUB: PICK ITEM 2, A, THEN START");
 }else if(kg.scene==K_DEAD||kg.scene==K_WIN){panel(fb,120,86,400,200);label(fb,245,107,kg.scene==K_WIN?"VICTORY":"GAME OVER");label(fb,160,146,"KILLS");num(fb,310,146,kg.kills);label(fb,160,178,"COINS EARNED");num(fb,310,178,kg.gold);label(fb,150,249,"F/A RETURN TO MAIN MENU");}
 if(kit_demo_mode==1)label(fb,230,48,kit_attacks[kit_demo_skill].name);
 if(kg.notice_timer&&kg.notice){panel(fb,100,300,440,20);label(fb,116,306,kg.notice);}
}
__attribute__((section(".text.ddr")))
void draw_hud(uint32_t fb,uint32_t hf,uint32_t sf,uint32_t mode,uint32_t elems){
 last_hw=hf;last_sw=sf;last_mode=mode;last_elems=elems;
 software=mode||force_software;ui_text=0;blit_batch_begin();interface(fb,hf,sf,mode,elems);
 /* Engine-drawn glyphs need no CPU write barrier between the geometry and the
    text commands; only a CPU-drawn (software / CPU-text) frame does. Keeping the
    batch open lets the text commands queue right behind the world's tail. */
 if(!(no_midfence&&gpu_text&&!software))blit_batch_end();
 /* Invalidate lines potentially read during the previous software frame before
    CPU glyph writes touch freshly DMA-rendered pixels in those same lines. */
 sync_cache();ui_text=1;blit_batch_begin();interface(fb,hf,sf,mode,elems);
 if(kg.scene==K_RUN)for(unsigned i=0;i<KFX_MAX;i++)if(keffects[i].life&&keffects[i].sprite==0xffff){int x=keffects[i].x/KQ-kg.cam_x,y=keffects[i].y/KQ-kg.cam_y-20;if(x>=0&&x<W-36&&y>=40&&y<H-35)num(fb,x,y,keffects[i].value);}
 blit_batch_end();ui_text=0;
}
/* Full-frame golden comparison, including every visible object, clipping,
   overlapping alpha and UI. Diagnostic only: simulation is frozen by the caller. */
__attribute__((section(".text.ddr"))) uint32_t audit_full(uint32_t fb,uint32_t *orphan,uint32_t *wrong,uint32_t *ox,uint32_t *oy,uint32_t *worst_col,uint32_t *worst_n){
 uint32_t other=fb==FB0?FB1:FB0,hf=last_hw,sf=last_sw,mode=last_mode,elems=last_elems;
 force_software=1;draw_world(other,1);draw_hud(other,hf,sf,mode,elems);sync_cache();force_software=0;
 uint32_t n=0,cols[W]={0};*ox=0;*oy=0;
 for(unsigned y=0;y<H;y++)for(unsigned x=0;x<W;x++)if(REG(fb+y*STRIDE+x*4)!=REG(other+y*STRIDE+x*4)){if(!n){*ox=x;*oy=y;}n++;cols[x]++;}
 *worst_col=0;*worst_n=0;for(unsigned x=0;x<W;x++)if(cols[x]>*worst_n){*worst_n=cols[x];*worst_col=x;}
 *orphan=0;*wrong=n;return n;
}
/* ---- Game-center UI hooks (appended last: they call rect/visual_sprite) ----
   The hub and the ported games draw through the same two-pass protocol as the
   Kit HUD: DMA geometry first, then glyphs. ui_end() fences, so the caller can
   safely CPU-read the frame, dump it over UART or present it. */
/* ui_geom_begin/ui_end deliberately leave `software` alone: the hub's audit
   flips it to 1 around a full re-render, and the two passes inside must keep
   using the CPU reference path. Only ui_set_software() changes it. */
__attribute__((section(".text.ddr"))) void ui_geom_begin(uint32_t fb){(void)fb;ui_text=0;blit_batch_begin();}
__attribute__((section(".text.ddr"))) void ui_text_begin(void){
 /* A CPU glyph pass must not race the engine's in-flight geometry writes;
    the GPU glyph path is a DMA command and only needs command ordering. */
 if(!(gpu_text&&affine_present)||software)blit_batch_end();
 sync_cache();ui_text=1;blit_batch_begin();
}
__attribute__((section(".text.ddr"))) void ui_end(void){blit_batch_end();ui_text=0;}
__attribute__((section(".text.ddr"))) void ui_set_software(unsigned on){software=on?1u:0u;}
__attribute__((section(".text.ddr"))) void ui_rect(uint32_t fb,int x,int y,int w,int h,uint32_t color){rect(fb,x,y,w,h,color);}
/* Localised 1x label: goes through the same dictionary the Kit UI uses, so an
   English string with a translation is drawn as 16x16 Chinese glyphs and an
   untranslated one falls through as ASCII. */
__attribute__((section(".text.ddr"))) void ui_label(uint32_t fb,int x,int y,const char *s,uint32_t color){draw_text(fb,(uint32_t)x,(uint32_t)y,s,color);}
__attribute__((section(".text.ddr"))) void ui_num(uint32_t fb,int x,int y,uint32_t v,uint32_t color){draw_num(fb,(uint32_t)x,(uint32_t)y,v,color);}
__attribute__((section(".text.ddr"))) void ui_visual(uint32_t fb,unsigned id,int32_t x,int32_t y,unsigned scale,uint32_t tint){
 visual_sprite(fb,id,x,y,scale,0,tint,0);
}
/* Magnified text through the affine engine: the glyph texture (16x16 Chinese,
   8x8 ASCII) is sampled with du=rv=65536/scale, so a heading costs one
   descriptor per character and no extra RAM.

   ONLY powers of two are used (1/2/4/8). 65536/3 truncates to 21845, and the
   resulting drift makes one source column 4 destination pixels wide and the
   last one only 2 - the glyph comes out visibly stretched. Powers of two divide
   65536 exactly, so every source pixel covers an identical square block. */
__attribute__((section(".text.ddr")))
void draw_text_scaled(uint32_t fb,int x,int y,unsigned scale,const char *text,uint32_t color){
 if(!ui_text)return;               /* glyphs belong to the text pass only */
 if(!scale||scale>8u)return;
 uint32_t du=65536u/scale;
 const unsigned char *s=(const unsigned char *)localize(text);
 int cx=x;
 while(*s){
  uint32_t cp=*s++;
  unsigned size=8;
  if(cp>=0xe0u&&cp<=0xefu&&s[0]&&s[1]&&(s[0]&0xc0)==0x80&&(s[1]&0xc0)==0x80){
   cp=((cp&15u)<<12)|((s[0]&63u)<<6)|(s[1]&63u);s+=2;size=16;
  }else if(cp>=0xc2u&&cp<=0xdfu&&s[0]&&(s[0]&0xc0)==0x80){
   cp=((cp&31u)<<6)|(s[0]&63u);s++;size=16;
  }
  unsigned gw=size*scale,adv=gw+scale;
  if(cx+(int)gw>(int)W)break;
  if(cp<128){
   const uint8_t *g=glyph((char)cp);
   if(!software&&affine_present&&gpu_text){
    Affine a={0};
    a.x=(uint16_t)cx;a.y=(uint16_t)(y<0?0:y);
    a.w=(uint16_t)gw;a.h=(uint16_t)gw;
    a.tw=8;a.th=8;a.du=(int32_t)du;a.rv=(int32_t)du;
    blit_affine((uint32_t)(uintptr_t)ascii_pixels[((uintptr_t)g-(uintptr_t)font_bits[0])/8],fb,&a,color,0);
   }else{
    /* CPU reference: identical sample-then-advance order as the engine. */
    uint32_t v=0;
    for(unsigned dy=0;dy<gw;dy++){
     unsigned sy=v>>16;v+=du;int py=y+(int)dy;
     if(sy>=8||py<0||py>=H)continue;
     uint32_t bits=g[sy],u=0;
     for(unsigned dx=0;dx<gw;dx++){
      unsigned sx=u>>16;u+=du;int px=cx+(int)dx;
      if(sx<8&&px>=0&&px<W&&(bits&(0x80u>>sx)))REG(fb+(uint32_t)py*STRIDE+(uint32_t)px*4)=color;
     }
    }
   }
  }else{
   const uint32_t *tex=zh_texture(cp);
   const uint16_t *bm=zh_glyph(cp);
   if(!tex||!bm){cx+=(int)adv;continue;}
   if(!software&&affine_present&&gpu_text){
    Affine a={0};
    a.x=(uint16_t)cx;a.y=(uint16_t)(y<0?0:y);
    a.w=(uint16_t)gw;a.h=(uint16_t)gw;
    a.tw=16;a.th=16;a.du=(int32_t)du;a.rv=(int32_t)du;
    blit_affine((uint32_t)(uintptr_t)tex,fb,&a,color,0);
   }else{
    uint32_t v=0;
    for(unsigned dy=0;dy<gw;dy++){
     unsigned sy=v>>16;v+=du;int py=y+(int)dy;
     if(sy>=16||py<0||py>=H)continue;
     uint32_t bits=bm[sy],u=0;
     for(unsigned dx=0;dx<gw;dx++){
      unsigned sx=u>>16;u+=du;int px=cx+(int)dx;
      if(sx<16&&px>=0&&px<W&&(bits&(0x8000u>>sx)))REG(fb+(uint32_t)py*STRIDE+(uint32_t)px*4)=color;
     }
    }
   }
  }
  cx+=(int)adv;
 }
}
/* Heading text: 32x32 Chinese glyphs at 1x or an exact 2x, ASCII glyphs scaled
   4x/8x so both scripts end up the same height. The 16x16 set is never
   magnified for headings - that is what made complex characters merge. */
__attribute__((section(".text.ddr")))
void draw_text_big(uint32_t fb,int x,int y,unsigned scale,const char *text,uint32_t color){
 if(!ui_text)return;
 if(scale!=1u&&scale!=2u)return;
 uint32_t du=65536u/scale;
 unsigned ascii_scale=scale*4u;                 /* 8 px glyph -> 32 px cell */
 uint32_t adu=65536u/ascii_scale;
 const unsigned char *s=(const unsigned char *)localize(text);
 int cx=x;
 while(*s){
  uint32_t cp=*s++;
  unsigned size=8;
  if(cp>=0xe0u&&cp<=0xefu&&s[0]&&s[1]&&(s[0]&0xc0)==0x80&&(s[1]&0xc0)==0x80){
   cp=((cp&15u)<<12)|((s[0]&63u)<<6)|(s[1]&63u);s+=2;size=32;
  }else if(cp>=0xc2u&&cp<=0xdfu&&s[0]&&(s[0]&0xc0)==0x80){
   cp=((cp&31u)<<6)|(s[0]&63u);s++;size=32;
  }
  unsigned gw,adv;
  if(cp<128&&size==8){gw=8u*ascii_scale;adv=gw+ascii_scale;}
  else{size=32;gw=32u*scale;adv=gw+scale;}
  if(cx+(int)gw>(int)W)break;
  if(cp<128&&size==8){
   const uint8_t *g=glyph((char)cp);
   if(!software&&affine_present&&gpu_text){
    Affine a={0};
    a.x=(uint16_t)cx;a.y=(uint16_t)(y<0?0:y);
    a.w=(uint16_t)gw;a.h=(uint16_t)gw;a.tw=8;a.th=8;
    a.du=(int32_t)adu;a.rv=(int32_t)adu;
    blit_affine((uint32_t)(uintptr_t)ascii_pixels[((uintptr_t)g-(uintptr_t)font_bits[0])/8],fb,&a,color,0);
   }else{
    uint32_t v=0;
    for(unsigned dy=0;dy<gw;dy++){
     unsigned sy=v>>16;v+=adu;int py=y+(int)dy;
     if(sy>=8||py<0||py>=H)continue;
     uint32_t bits=g[sy],u=0;
     for(unsigned dx=0;dx<gw;dx++){
      unsigned sx=u>>16;u+=adu;int px=cx+(int)dx;
      if(sx<8&&px>=0&&px<W&&(bits&(0x80u>>sx)))REG(fb+(uint32_t)py*STRIDE+(uint32_t)px*4)=color;
     }
    }
   }
  }else{
   const uint32_t *tex=zh_big_texture(cp);
   const uint32_t *bm=zh_big_bitmap(cp);
   if(!tex||!bm){cx+=(int)adv;continue;}
   if(!software&&affine_present&&gpu_text){
    Affine a={0};
    a.x=(uint16_t)cx;a.y=(uint16_t)(y<0?0:y);
    a.w=(uint16_t)gw;a.h=(uint16_t)gw;a.tw=32;a.th=32;
    a.du=(int32_t)du;a.rv=(int32_t)du;
    blit_affine((uint32_t)(uintptr_t)tex,fb,&a,color,0);
   }else{
    uint32_t v=0;
    for(unsigned dy=0;dy<gw;dy++){
     unsigned sy=v>>16;v+=du;int py=y+(int)dy;
     if(sy>=32||py<0||py>=H)continue;
     uint32_t bits=bm[sy],u=0;
     for(unsigned dx=0;dx<gw;dx++){
      unsigned sx=u>>16;u+=du;int px=cx+(int)dx;
      if(sx<32&&px>=0&&px<W&&(bits&(0x80000000u>>sx)))REG(fb+(uint32_t)py*STRIDE+(uint32_t)px*4)=color;
     }
    }
   }
  }
  cx+=(int)adv;
 }
}
/* Opaque image blit for the launcher preview. In the geometry pass it is one
   engine COPY; in the software reference the same pixels are copied by the CPU,
   so the hub audit still compares like with like. */
__attribute__((section(".text.ddr")))
void ui_image(uint32_t fb,uint32_t src,int x,int y,int w,int h,uint32_t ss){
 if(ui_text)return;
 if(x<0||y<0||x+w>W||y+h>H||w<=0||h<=0)return;
 if(software){
  for(int row=0;row<h;row++)
   for(int col=0;col<w;col++)
    REG(fb+(uint32_t)(y+row)*STRIDE+(uint32_t)(x+col)*4)=REG(src+(uint32_t)row*ss+(uint32_t)col*4);
  return;
 }
 blit(OP_COPY,src,fb+(uint32_t)y*STRIDE+(uint32_t)x*4,(uint32_t)w,(uint32_t)h,ss,STRIDE,0,0,0);
}
