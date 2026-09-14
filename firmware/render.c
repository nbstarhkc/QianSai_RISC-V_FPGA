/* Rendering: 8x8 bitmap font, the pure-CPU software sprite baseline, and the
   hardware-drawn world/HUD layers. Reads game state through game.h externs. */
#include "game.h"
#include "locale/font_zh.h"
#include "kit/visual.h"
#include "kit/demo.h"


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
static uint32_t last_hw,last_sw,last_mode,last_elems;
uint32_t cost_bg,cost_enemy,cost_copy,calls_bg,calls_enemy,calls_copy;
__attribute__((section(".text.ddr"))) void draw_text(uint32_t fb,uint32_t x,uint32_t y,const char *text,uint32_t color){
 if(!ui_text)return;
 const unsigned char *s=(const unsigned char *)localize(text);
 while(*s&&x<(uint32_t)W){
  uint32_t cp=*s++,width=9;
  if(cp>=0xe0u&&cp<=0xefu&&s[0]&&s[1]&&(s[0]&0xc0)==0x80&&(s[1]&0xc0)==0x80){cp=((cp&15u)<<12)|((s[0]&63u)<<6)|(s[1]&63u);s+=2;}
  else if(cp>=0xc2u&&cp<=0xdfu&&s[0]&&(s[0]&0xc0)==0x80){cp=((cp&31u)<<6)|(s[0]&63u);s++;}
  if(cp<128){const uint8_t *g=glyph((char)cp);
   for(unsigned r=0;r<8&&y+r+4<(unsigned)H;r++)for(unsigned c=0;c<8&&x+c<(unsigned)W;c++)if(g[r]&(0x80u>>c))REG(fb+(y+r+4)*STRIDE+(x+c)*4)=color;
  }else{width=16;const uint16_t *g=zh_glyph(cp);
   if(g)for(unsigned r=0;r<16&&y+r<(unsigned)H;r++)for(unsigned c=0;c<16&&x+c<(unsigned)W;c++)if(g[r]&(0x8000u>>c))REG(fb+(y+r)*STRIDE+(x+c)*4)=color;
  }
  x+=width;
 }
}
__attribute__((section(".text.ddr"))) void draw_num(uint32_t fb,uint32_t x,uint32_t y,uint32_t v,uint32_t color){
 char s[12],r[12];unsigned n=0;do{r[n++]=(char)('0'+v%10);v/=10;}while(v);for(unsigned i=0;i<n;i++)s[i]=r[n-1-i];s[n]=0;draw_text(fb,x,y,s,color);
}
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
 Affine a;if(!affine_make_cropped(&a,tw,th,cx,cy,width,height,angle,flip,shear,crop))return;
 if(!software&&affine_present){blit_affine((uint32_t)(uintptr_t)pixels,fb,&a,tint,add);return;}
 /* Fallback on old hardware must fence geometry before CPU touches the FB. */
 if(!software){blit_fence();sync_cache();}
 for(unsigned y=0;y<a.h;y++){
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
static void shadow_sprite(uint32_t fb,unsigned type,int32_t x,int32_t y,unsigned alpha){
 const KitEnemyVisual *e=&kit_enemy_visuals[type];
 visual_sprite(fb,e->shadow_sprite,x,y,256,0,(alpha<<24)|(e->shadow&0xffffffu),0);
}
extern const uint32_t kit_player_frames[];
static void player_sprite(uint32_t fb){
 unsigned action=(kg.keys||kg.autopilot)?1u:0u,frame=(kg.frame*8u/60u)%8u;
 const uint32_t *src=kit_player_frames+(kg.character*16u+action*8u+frame)*4096u;
 transformed(fb,src,64,64,kg.x-kg.cam_x*KQ,kg.y-kg.cam_y*KQ-10*KQ,64*KQ,64*KQ,0,kg.facing,0,0xffffffffu,kit_hit_add(kg.player_hit),kit_player_crops[kg.character*16u+action*8u+frame]);
}
static void enemy_sprite(uint32_t fb,unsigned i){
 KEnemy *e=&kenemies[i];unsigned id=kit_enemy_defs[e->type].sprite;const KitSprite *s=&kit_sprites[id];
 int32_t x=e->x-kg.cam_x*KQ,y=e->y-kg.cam_y*KQ,bob,shear;
 kit_enemy_wobble(e->type,kenemy_phase[i]>>8,&bob,&shear);
 transformed(fb,kit_atlas+s->offset/4,s->w,s->h,x,y+bob,s->w*KQ,s->h*KQ,0,e->vx<0,shear,e->burn?0xffff0000u:0xffffffffu,kit_hit_add(e->hit),AFFINE_CROP(s->x,s->y,s->cw,s->ch));
}
static void death_sprite(uint32_t fb,unsigned i){
 KDeath *d=&kdeaths[i];const KitEnemyVisual *e=&kit_enemy_visuals[d->type];unsigned age=18-d->life;
 int32_t x=d->x-kg.cam_x*KQ,y=d->y-kg.cam_y*KQ,bob,shear;kit_enemy_wobble(d->type,d->phase>>8,&bob,&shear);
 const KitVisualSprite *s=&kit_visual_sprites[e->death+age];
 transformed(fb,kit_effect_pixels+s->offset/4,s->w,s->h,x,y+bob,s->dw,s->dh,0,d->flip,shear,0xffffffffu,0,s->crop);
}
static uint32_t mix_color(uint32_t a,uint32_t b,unsigned t){
 uint32_t out=0;for(unsigned c=0;c<4;c++){unsigned v=(((a>>(c*8))&255)*(256-t)+((b>>(c*8))&255)*t)/256;out|=v<<(c*8);}return out;
}
static void trails(uint32_t fb){
 const uint32_t *white=kit_effect_pixels+kit_visual_sprites[KIT_WHITE_VISUAL].offset/4;
 for(unsigned i=0;i<KP_MAX;i++){
  KTrail *t=&ktrails[i];if(t->count<2||t->skill>=9)continue;
  const KitSkillVisual *v=&kit_skill_visuals[t->skill];unsigned duration=v->trail_frames;if(!duration)continue;
  unsigned newest=(t->head+KTRAIL_POINTS-1)%KTRAIL_POINTS;
  if(kg.frame-t->point[newest].frame>=duration)continue;
  unsigned step=duration>8?4:1;
  for(unsigned n=0;n+1<t->count;n+=step){
   unsigned end=n+step;if(end>=t->count)end=t->count-1;
   KTrailPoint *a=&t->point[(newest+KTRAIL_POINTS-n)%KTRAIL_POINTS],*b=&t->point[(newest+KTRAIL_POINTS-end)%KTRAIL_POINTS];
   unsigned age=kg.frame-a->frame;if(age>=duration)break;
   int32_t dx=a->x-b->x,dy=a->y-b->y;if(!dx&&!dy)continue;
   unsigned angle=affine_angle(dx,dy),f=(age*256)/duration;
   /* Hermite width curve: zero slopes at both endpoints, as serialized. */
   unsigned f2=f*f/256,smooth=f2*(768-2*f)/256;
   int32_t width=(int32_t)((uint32_t)v->trail_width*(256-smooth)/256);width=width*t->scale/256;if(width<256)width=256;
   int32_t co=trig_cos[(angle>>1)&127],si=trig_sin[(angle>>1)&127],length=(dx*co+dy*si)/256+128;
   uint32_t tint=mix_color(v->trail_start,v->trail_end,f);if(t->evolved&&t->skill==KS_CIRCULARMOTION)tint=0xffffff00u;
   transformed(fb,white,1,1,(a->x+b->x)/2-kg.cam_x*KQ,(a->y+b->y)/2-kg.cam_y*KQ,length,width,angle,0,0,tint,0,AFFINE_CROP(0,0,1,1));
  }
 }
}
static void projectile_sprite(uint32_t fb,KProjectile *p){
 int32_t x=p->x-kg.cam_x*KQ,y=p->y-kg.cam_y*KQ;
 if(p->skill==9){const KitSprite *s=&kit_sprites[p->sprite];transformed(fb,kit_atlas+s->offset/4,s->w,s->h,x,y,s->w*KQ,s->h*KQ,affine_angle(p->vx,p->vy),0,0,0xffffffffu,0,AFFINE_CROP(s->x,s->y,s->cw,s->ch));return;}
 const KitSkillVisual *v=&kit_skill_visuals[p->skill];unsigned angle=0,scale=p->visual_scale;uint32_t tint=0xffffffffu;
 if(p->skill==KS_BOTHSIDE||p->skill==KS_TONEAREST)angle=(affine_angle(p->vx,p->vy)+(unsigned)v->direction_offset)&255u;
 if(p->skill==KS_FOURCORNER)angle=(256u-p->angle)&255u;
 if(p->skill==KS_CIRCULARMOTION)angle=(256u-(p->angle>>8))&255u;
 if(p->evolved){if(p->skill==KS_BOUNCING)tint=0xffff8080u;if(p->skill==KS_TONEAREST)tint=0xffff0000u;if(p->skill==KS_CIRCULARMOTION)tint=0xffffff00u;}
 if(p->skill==KS_RANDOM){scale=kit_demo_mode?p->visual_scale:256;tint=(p->life*255u/30u)<<24|0xffffffu;}
 if(p->skill==KS_CHAIN&&!kit_demo_mode)scale=256; /* Source Chain cast does not modify Area. */
 visual_sprite(fb,v->sprite,x,y,scale,angle,tint,0);
}
static int32_t entity_y(unsigned id){return id<KE_MAX?kenemies[id].y:kdeaths[id-KE_MAX].y;}
static void world_sprite(uint32_t fb,unsigned id,int32_t x,int32_t y,unsigned flip){
 const KitSprite *s=&kit_sprites[id];sprite(fb,id,x/KQ-kg.cam_x-s->w/2,y/KQ-kg.cam_y-s->h/2,flip,0);
}
static uint32_t map_bright(uint32_t p){
 uint32_t out=p&0xff000000u;for(unsigned c=0;c<3;c++){unsigned v=((p>>(c*8))&255u)*KIT_MAP_BRIGHTNESS/256u;if(v>255)v=255;out|=v<<(c*8);}return out;
}
void kit_upload(void){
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
 sync_cache();barrier();report("kit_atlas_bytes=",KIT_ATLAS_BYTES);
}
static unsigned terrain(int x,int y){uint32_t hash=(uint32_t)x*0x1f123bb5u^(uint32_t)y*0x5f356495u^0x17853921u;hash^=hash>>16;hash*=0x45d9f3bu;hash^=hash>>16;
 unsigned r=hash%213u;for(unsigned i=0;i<6;i++){if(r<kit_terrain[i][1])return i;r-=kit_terrain[i][1];}return 0;
}
void draw_world(uint32_t fb,int sw){
 ui_text=0;software=(unsigned)sw||force_software;blit_batch_begin();unsigned start=eng_cycles;
 /* The original common grass tile is exactly one colour. One fill plus sparse
    weighted detail tiles is pixel-identical to redrawing all 240 terrain tiles. */
 rect(fb,0,0,W,H,map_bright(0xff112717u));calls_bg++;
 for(int y=kg.cam_y/32;y<=(kg.cam_y+H-1)/32;y++)for(int x=kg.cam_x/32;x<=(kg.cam_x+W-1)/32;x++){
  unsigned t=terrain(x,y);if(t){sprite(fb,kit_terrain[t][0],x*32-kg.cam_x,y*32-kg.cam_y,0,1);calls_bg++;}
 }
 blit_fence();cost_bg+=eng_cycles-start;start=eng_cycles;
 /* Stable radix order has bounded work even with hundreds of enemies. */
 uint16_t order[KE_MAX+KDEATH_MAX],temp[KE_MAX+KDEATH_MAX],counts[256];unsigned n=0;
 for(unsigned i=0;i<KE_MAX+KDEATH_MAX;i++){
  int32_t ex,ey;if(i<KE_MAX){if(!kenemies[i].alive)continue;ex=kenemies[i].x;ey=kenemies[i].y;}
  else{if(!kdeaths[i-KE_MAX].life)continue;ex=kdeaths[i-KE_MAX].x;ey=kdeaths[i-KE_MAX].y;}
  int x=ex/KQ-kg.cam_x,y=ey/KQ-kg.cam_y;if(x< -64||x>W+64||y< -64||y>H+64)continue;order[n++]=(uint16_t)i;
 }
 for(unsigned pass=0;pass<4;pass++){
  for(unsigned j=0;j<256;j++)counts[j]=0;
  for(unsigned j=0;j<n;j++)counts[(((uint32_t)entity_y(order[j])^0x80000000u)>>(pass*8))&255]++;
  unsigned sum=0;for(unsigned j=0;j<256;j++){unsigned count=counts[j];counts[j]=(uint16_t)sum;sum+=count;}
  for(unsigned j=0;j<n;j++){unsigned bucket=(((uint32_t)entity_y(order[j])^0x80000000u)>>(pass*8))&255;temp[counts[bucket]++]=order[j];}
  for(unsigned j=0;j<n;j++)order[j]=temp[j];
 }
 /* Ground effects precede every body: a neighbour's shadow must never paint
    over the player, another enemy, a prop or a pickup in crowded scenes. */
 for(unsigned k=0;k<n;k++){
  unsigned i=order[k];
  if(i<KE_MAX){
   KEnemy *e=&kenemies[i];int32_t x=e->x-kg.cam_x*KQ,y=e->y-kg.cam_y*KQ;
   if(e->slow||e->freeze)visual_sprite(fb,KIT_SLOW_VISUAL,x,y+16*KQ,256,0,0xffffffffu,0);
   else shadow_sprite(fb,e->type,x,y,kit_enemy_visuals[e->type].shadow>>24);
  }else{
   KDeath *d=&kdeaths[i-KE_MAX];unsigned age=18-d->life;
   if(age<9)shadow_sprite(fb,d->type,d->x-kg.cam_x*KQ,d->y-kg.cam_y*KQ,(kit_enemy_visuals[d->type].shadow>>24)*(9-age)/9);
  }
 }
 visual_sprite(fb,kit_player_shadows[kg.character],kg.x-kg.cam_x*KQ,kg.y-kg.cam_y*KQ,256,0,0xc4000000u,0);
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive||kprops[i].fade){
  KProp *p=&kprops[i];unsigned alpha=p->alive?196:p->fade*196u/21u;
  visual_sprite(fb,KIT_PROP_SHADOW,p->x-kg.cam_x*KQ,p->y-kg.cam_y*KQ,256,0,alpha<<24,0);
 }
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive||kprops[i].fade){
  KProp *p=&kprops[i];unsigned age=p->alive?0:21-p->fade;
  if(p->alive||age<18)visual_sprite(fb,p->alive?KIT_PROP_BASE:KIT_PROP_DEATH+age,p->x-kg.cam_x*KQ,p->y-kg.cam_y*KQ,256,0,0xffffffffu,0);
 }
 for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive)world_sprite(fb,kit_pickup_sprites[kdrops[i].type],kdrops[i].x,kdrops[i].y,0);
 unsigned player_drawn=0;
 for(unsigned k=0;k<n;k++){
  unsigned i=order[k];if(!player_drawn&&entity_y(i)>kg.y){player_sprite(fb);player_drawn=1;}
  if(i<KE_MAX)enemy_sprite(fb,i);else death_sprite(fb,i-KE_MAX);calls_enemy++;
 }
 if(!player_drawn)player_sprite(fb);
 blit_fence();cost_enemy+=eng_cycles-start;start=eng_cycles;
 trails(fb);
 for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive){projectile_sprite(fb,&kprojectiles[i]);calls_copy++;}
 for(unsigned i=0;i<KFX_MAX;i++)if(keffects[i].life&&keffects[i].sprite!=0xffff)world_sprite(fb,keffects[i].sprite,keffects[i].x,keffects[i].y,0);
 if(god_mode){int x=kg.x/KQ-kg.cam_x,y=kg.y/KQ-kg.cam_y;rect(fb,x-18,y-26,36,2,0xff50d0ffu);rect(fb,x-18,y+24,36,2,0xff50d0ffu);}
 blit_batch_end();cost_copy+=eng_cycles-start;
}
static void panel(uint32_t fb,int x,int y,int w,int h){rect(fb,x,y,w,h,0xff151b26u);rect(fb,x,y,w,2,0xffb69557u);rect(fb,x,y+h-2,w,2,0xffb69557u);}
static void label(uint32_t fb,int x,int y,const char *s){draw_text(fb,(unsigned)x,(unsigned)y,s,0xfff2ead9u);}
static void num(uint32_t fb,int x,int y,unsigned value){draw_num(fb,(unsigned)x,(unsigned)y,value,0xffffffffu);}
__attribute__((section(".text.ddr"))) static void interface(uint32_t fb,unsigned hf,unsigned sf,unsigned mode,unsigned elems){
 rect(fb,0,0,W,44,0xff0b1018u);
 label(fb,8,5,"HP");num(fb,43,5,(unsigned)kg.hp);label(fb,94,5,"LV");num(fb,130,5,kg.level);
 label(fb,178,5,"KILLS");num(fb,214,5,kg.kills);label(fb,273,5,"COINS");num(fb,310,5,kg.gold);
 label(fb,397,5,"HW");num(fb,433,5,hf);label(fb,483,5,"SW");num(fb,519,5,sf);label(fb,570,5,mode?"CPU":"FPGA");
 rect(fb,8,20,100,5,0xff61282cu);if(kg.maxhp)rect(fb,8,20,kg.hp*100/kg.maxhp,5,0xfff06363u);
 unsigned sec=kg.frame/60;char time[6]={(char)('0'+sec/600%10),(char)('0'+sec/60%10),':',(char)('0'+sec/10%6),(char)('0'+sec%10),0};label(fb,285,21,time);
 label(fb,434,21,"ON SCREEN");num(fb,478,21,elems);
 rect(fb,0,40,W,3,0xff283643u);if(kg.xp_need)rect(fb,0,40,(int)((kg.xp<kg.xp_need?kg.xp:kg.xp_need)*W/kg.xp_need),3,0xff65bedau);
 unsigned x=10;for(unsigned i=0;i<9;i++)if(kg.active_level[i]){sprite(fb,kit_attacks[i].icon,(int)x,H-34,0,0);if(kg.evolved[i])rect(fb,(int)x,H-2,32,2,0xffffdf60u);x+=35;}
 x=420;for(unsigned i=0;i<14;i++)if(kg.passive_level[i]){sprite(fb,kit_attributes[i].icon,(int)x,H-34,0,0);x+=35;}
 if(kg.scene==K_MAIN){panel(fb,74,64,492,222);label(fb,232,83,"SURVIVORS ROGUELIKE KIT");label(fb,270,108,"VERSION 1.7");
  const char *items[]={"START RUN","POWER UPS","SELECT STAGE"};for(unsigned i=0;i<3;i++){int y=147+(int)i*36;if(i==kg.selection)rect(fb,196,y-7,250,26,0xff354356u);label(fb,218,y,items[i]);}
  label(fb,134,304,"WASD SELECT   F CONFIRM   Q BACK");
 }else if(kg.scene==K_CHARACTER){panel(fb,28,53,584,251);label(fb,192,67,"SELECT CHARACTER");
  for(unsigned i=0;i<3;i++){int cx=45+(int)i*192;if(i==kg.selection)rect(fb,cx,90,168,194,0xff354356u);sprite(fb,kit_players[i].portrait,cx+52,98,0,0);label(fb,cx+35,205,kit_players[i].name);sprite(fb,kit_attacks[kit_players[i].skill].icon,cx+68,226,0,0);
   if(!(ksave.unlocked&(1u<<i))){num(fb,cx+25,272,kit_players[i].price);label(fb,cx+63,272,"COINS");}}
 }else if(kg.scene==K_STAGE){panel(fb,60,65,520,219);label(fb,205,81,"SELECT STAGE");for(unsigned i=0;i<2;i++){int cx=90+(int)i*252;if(i==kg.selection)rect(fb,cx,119,220,124,0xff354356u);label(fb,cx+34,138,i?"SECOND LEVEL":"FIRST LEVEL");label(fb,cx+38,175,"GRASSLAND");label(fb,cx+20,203,"12 MINUTE STAGE");}label(fb,225,263,"BOTH SOURCE ENTRIES USE THE SAME MAP");
 }else if(kg.scene==K_POWER){panel(fb,23,46,594,286);label(fb,196,58,"PERMANENT POWER UPS");label(fb,411,77,"GOLD");num(fb,466,77,ksave.gold);
  for(unsigned i=0;i<14;i++){int cx=40+(int)(i%2)*294,y=102+(int)(i/2)*28;if(i==kg.selection)rect(fb,cx-3,y-4,280,25,0xff354356u);label(fb,cx,y,kit_attributes[i].name);num(fb,cx+150,y,ksave.level[i]);if(ksave.level[i]<kit_powers[i].max_level)num(fb,cx+205,y,kit_powers[i].cost[ksave.level[i]]);else label(fb,cx+205,y,"MAX");}
 }else if(kg.scene==K_DRAFT){panel(fb,24,88,592,200);label(fb,227,102,"CHOOSE AN UPGRADE");
  for(unsigned i=0;i<3;i++){int cx=40+(int)i*195;if(i==kg.selection)rect(fb,cx,130,178,135,0xff354356u);sprite(fb,kit_offer_icon(kg.offers[i]),cx+69,145,0,0);label(fb,cx+9,192,kit_offer_name(kg.offers[i]));label(fb,cx+18,223,"LEVEL");num(fb,cx+81,223,kit_offer_level(kg.offers[i])+1);}
 }else if(kg.scene==K_CHEST){panel(fb,92,76,456,224);label(fb,231,92,"TREASURE");for(unsigned i=0;i<kg.offer_count;i++){unsigned id=kg.offers[i];int y=119+(int)i*30;sprite(fb,kit_offer_icon(id),116,y-7,0,0);label(fb,160,y,kit_offer_name(id));if(id<9&&kg.active_level[id]==11)label(fb,365,y,"EVOLVE");}label(fb,195,282,"F CLAIM ALL REWARDS");
 }else if(kg.scene==K_PAUSE||kg.scene==K_QUIT){panel(fb,142,92,356,178);label(fb,245,108,kg.scene==K_PAUSE?"PAUSED":"END THIS RUN");
  const char *items[2]={kg.scene==K_PAUSE?"RESUME RUN":"CANCEL",kg.scene==K_PAUSE?"RETURN TO MAIN MENU":"CONFIRM END RUN"};
  for(unsigned i=0;i<2;i++){int y=145+(int)i*36;if(kg.selection==i)rect(fb,160,y-4,320,28,0xff354356u);label(fb,191,y,items[i]);}
  label(fb,174,239,kg.scene==K_PAUSE?"WASD SELECT   F CONFIRM   Q BACK":"EARNED COINS WILL BE SAVED");
 }else if(kg.scene==K_DEAD||kg.scene==K_WIN){panel(fb,120,86,400,200);label(fb,245,107,kg.scene==K_WIN?"VICTORY":"GAME OVER");label(fb,160,146,"KILLS");num(fb,310,146,kg.kills);label(fb,160,178,"COINS EARNED");num(fb,310,178,kg.gold);label(fb,174,249,"F RETURN TO MAIN MENU");}
 if(kit_demo_mode==1)label(fb,230,48,kit_attacks[kit_demo_skill].name);
 if(kg.notice_timer&&kg.notice){panel(fb,100,300,440,20);label(fb,116,306,kg.notice);}
}
void draw_hud(uint32_t fb,uint32_t hf,uint32_t sf,uint32_t mode,uint32_t elems){
 last_hw=hf;last_sw=sf;last_mode=mode;last_elems=elems;
 software=mode||force_software;ui_text=0;blit_batch_begin();interface(fb,hf,sf,mode,elems);blit_batch_end();
 /* Invalidate lines potentially read during the previous software frame before
    CPU glyph writes touch freshly DMA-rendered pixels in those same lines. */
 sync_cache();ui_text=1;interface(fb,hf,sf,mode,elems);
 if(kg.scene==K_RUN)for(unsigned i=0;i<KFX_MAX;i++)if(keffects[i].life&&keffects[i].sprite==0xffff){int x=keffects[i].x/KQ-kg.cam_x,y=keffects[i].y/KQ-kg.cam_y-20;if(x>=0&&x<W-36&&y>=40&&y<H-35)num(fb,x,y,keffects[i].value);}
 ui_text=0;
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
