#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../firmware/game.h"
#include "../firmware/tile.h"
#include "../firmware/kit/demo.h"

uint32_t affine_present=1,affine_uncached,row_pipeline=1,background_pipeline=1;
uint32_t read_pipe2,write_pipe2,dual_sample,bg_eager,burst_cap;
uint32_t god_mode,eng_cycles,trail_ticks;
static unsigned commands,read_rows,write_rows,read_pixels,write_pixels;
uint32_t tick(void){return 0;}
void sync_cache(void){}
void blit_textures_changed(void){}
void barrier(void){}
void report(const char *s,uint32_t n){(void)s;(void)n;}
void blit_fence(void){}
void blit_batch_begin(void){}
void blit_batch_end(void){}
/* hw.c is MMIO-only and cannot be linked on the host: the non-blocking phase
   sampler, the queue-exhaustion flag it uses and the command counter are the
   only symbols render.c needs from it. */
uint32_t no_midfence=1;
void blit_sample(void){}
uint32_t blit_cmds;
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
          uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags){
 if(tile_recording&&tile_record_blit(op,src,dst,w,h,ss,ds,color,key,flags))return;
 commands++;
 for(unsigned y=0;y<h;y++){
  if(op!=OP_FILL){read_rows++;read_pixels+=w;}
  if(op==OP_BLEND){read_rows++;read_pixels+=w;}
  write_rows++;write_pixels+=w;
  for(unsigned x=0;x<w;x++){
   uint32_t fg=op==OP_FILL?color:REG(src+y*ss+x*4),addr=dst+y*ds+x*4;
   if((flags&1u)&&(fg&0xffffffu)==(key&0xffffffu))continue;
   REG(addr)=op==OP_BLEND?affine_blend(fg,REG(addr)):fg;
  }
 }
}
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t color){
 blit(OP_FILL,0,fb+y*STRIDE+x*4,w,h,0,STRIDE,color,0,0);
}
void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 if(tile_recording&&tile_record_affine(src,fb,a,tint,add))return;
 commands++;
 for(unsigned y=0;y<a->h;y++){
  unsigned partial=0,nonzero=0;
  for(unsigned x=0;x<a->w;x++){
   int u=(a->u+(int)x*a->du+(int)y*a->ru)>>16,v=(a->v+(int)x*a->dv+(int)y*a->rv)>>16;
   uint32_t fg=0;
   if(u>=0&&u<a->tw&&v>=0&&v<a->th)fg=affine_shade(REG(src+(unsigned)(v*a->tw+u)*4),tint,add);
   unsigned alpha=fg>>24;partial|=alpha&&alpha!=255;nonzero|=alpha;
   if(alpha){uint32_t stride=fb==TILE_BASE?TILE_STRIDE:STRIDE;
    uint32_t dst=fb+(a->y+y)*stride+(a->x+x)*4;REG(dst)=affine_blend(fg,REG(dst));}
  }
  if(partial){read_rows++;read_pixels+=a->w;}
  if(nonzero){write_rows++;write_pixels+=a->w;}
 }
}
/* Ground path: the firmware submits a scalar affine descriptor; the host
   reference expands it into the same Affine draw so both halves match. */
void blit_affine_scalars(uint32_t src,uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,
 int32_t u,int32_t v,int32_t du,int32_t dv,int32_t ru,int32_t rv,
 uint32_t twth,uint32_t tint,uint32_t add){
 Affine a={0};
 a.x=(uint16_t)x;a.y=(uint16_t)y;a.w=(uint16_t)w;a.h=(uint16_t)h;
 a.u=u;a.v=v;a.du=du;a.dv=dv;a.ru=ru;a.rv=rv;
 a.tw=(uint16_t)(twth&0xffffu);a.th=(uint16_t)(twth>>16);
 blit_affine(src,fb,&a,tint,add);
}
int main(void){
 void *mem=mmap((void *)(uintptr_t)FB0,0x570000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);
 assert(mem!=MAP_FAILED);kit_init(12345);kit_upload();tile_present=1;
 /* The showcase must draw every skill icon, including the last passive.
    An empty affine crop used to silently leave this entire row blank. */
 kit_demo_mode=8;tile_enabled=0;
 draw_hud(FB0,0,0,1,0);
 for(unsigned i=0;i<23;i++){
  unsigned ink=0;
  for(unsigned y=H-23;y<H-3;y++)for(unsigned x=8+i*27;x<28+i*27;x++)
   if(REG(FB0+y*STRIDE+x*4)!=0xff0b1018u)ink++;
  assert(ink>20);
 }
 draw_hud(FB1,0,0,0,0);
 assert(!memcmp((void *)(uintptr_t)(FB0+(H-24)*STRIDE),
                (void *)(uintptr_t)(FB1+(H-24)*STRIDE),24*STRIDE));
 puts("Showcase HUD: all 23 skill icons visible in bounds, CPU/DMA pixels identical PASS");
 /* A ground aura must remain translucent even with overlapping active casts.
    Compare the actual renderer with its unobscured world and DMA reference. */
 kit_start(0,0);kit_demo_mode=0;tile_enabled=0;
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=0;
 draw_world(FB0,1);
 kprojectiles[0]=(KProjectile){.x=kg.x,.y=kg.y,.alive=1,.skill=KS_INSIDESCOPE,
  .life=237,.visual_scale=256,.radius=48};
 draw_world(FB1,1);
 unsigned aura_changed=0;
 for(unsigned y=44;y<H;y++)for(unsigned x=0;x<W;x++){
  uint32_t a=REG(FB0+y*STRIDE+x*4),b=REG(FB1+y*STRIDE+x*4);
  if(a!=b)aura_changed++;
  for(unsigned c=0;c<3;c++){int delta=(int)((a>>(c*8))&255u)-(int)((b>>(c*8))&255u);assert(delta>=-73&&delta<=73);}
 }
 assert(aura_changed>100);
 for(unsigned i=1;i<8;i++)kprojectiles[i]=kprojectiles[0];
 draw_world(FB0,1);
 assert(!memcmp((void *)(uintptr_t)(FB0+44*STRIDE),(void *)(uintptr_t)(FB1+44*STRIDE),(H-44)*STRIDE));
 draw_world(FB1,0);
 assert(!memcmp((void *)(uintptr_t)(FB0+44*STRIDE),(void *)(uintptr_t)(FB1+44*STRIDE),(H-44)*STRIDE));
 puts("Blood aura: translucent red ground layer, 8 overlapping casts equal one layer, CPU/DMA pixels identical PASS");
 const unsigned modes[]={2,4,5,3};
 for(unsigned m=0;m<4;m++){
  kg.random=12345;kit_demo_begin(modes[m]);
  if(modes[m]==3)for(unsigned i=0;i<900;i++){if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');kit_demo_step();}
  commands=read_rows=write_rows=read_pixels=write_pixels=0;
  tile_enabled=0;draw_world(FB0,1);
  assert(commands==0); /* The golden renderer must not submit asynchronous DMA. */
  draw_world(FB1,0);
  assert(!memcmp((void *)(uintptr_t)(FB0+44*STRIDE),(void *)(uintptr_t)(FB1+44*STRIDE),(H-44)*STRIDE));
  printf("world mode=%u commands=%u read_rows=%u write_rows=%u read_pixels=%u write_pixels=%u PASS\n",modes[m],commands,read_rows,write_rows,read_pixels,write_pixels);
  tile_enabled=1;draw_world(FB1,0);
  assert(!memcmp((void *)(uintptr_t)(FB0+44*STRIDE),(void *)(uintptr_t)(FB1+44*STRIDE),(H-44)*STRIDE));
  assert(!tile_fallbacks);
  printf("tile world mode=%u recorded=%u references=%u exact pixels PASS\n",modes[m],tile_commands,tile_references);
 }
 /* Exercise both bounded storage limits. Prefix replay and subsequent direct
    commands must produce the whole image, including the command that overflowed. */
 for(unsigned kind=0;kind<2;kind++){
  REG(TILES)=0x80402010u;
  tile_enabled=0;fill_rect(FB0,0,44,W,H-44,0xff123456u);
  for(unsigned i=0;i<(kind?650u:4200u);i++){
   if(kind)fill_rect(FB0,0,44,W,H-44,0xff000000u+i*1123u);
   else blit(OP_BLEND,TILES,FB0+(44+i%(H-44))*STRIDE+(i*17%W)*4,1,1,4,STRIDE,0,0,0);
  }
  tile_enabled=1;tile_begin(FB1,0);fill_rect(FB1,0,44,W,H-44,0xff123456u);
  for(unsigned i=0;i<(kind?650u:4200u);i++){
   if(kind)fill_rect(FB1,0,44,W,H-44,0xff000000u+i*1123u);
   else blit(OP_BLEND,TILES,FB1+(44+i%(H-44))*STRIDE+(i*17%W)*4,1,1,4,STRIDE,0,0,0);
  }
  tile_end();assert(tile_fallbacks==kind+1);
  assert(!memcmp((void *)(uintptr_t)(FB0+44*STRIDE),(void *)(uintptr_t)(FB1+44*STRIDE),(H-44)*STRIDE));
  printf("Tile %s capacity fallback preserves every pixel PASS\n",kind?"reference":"command");
 }
 munmap(mem,0x570000);return 0;
}
