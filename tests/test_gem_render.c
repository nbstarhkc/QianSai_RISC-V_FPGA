#define _GNU_SOURCE
#include <assert.h>
#include <sys/mman.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/render.c"
KState kg;
uint32_t affine_present=1;
static unsigned commands;
void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 commands++;assert(tint==0xffffffffu&&!add);assert(a->tw==24&&a->th==24);
 for(unsigned y=0;y<a->h;y++)for(unsigned x=0;x<a->w;x++){
  int u=(a->u+(int)x*a->du+(int)y*a->ru)>>16,v=(a->v+(int)x*a->dv+(int)y*a->rv)>>16;
  assert(u>=0&&u<a->tw&&v>=0&&v<a->th);
  uint32_t p=REG(src+(unsigned)(v*a->tw+u)*4),dst=fb+((a->y+y)*W+a->x+x)*4;
  if(p>>24)REG(dst)=affine_blend(p,REG(dst));
 }
}
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags){
 (void)op;(void)src;(void)dst;(void)w;(void)h;(void)ss;(void)ds;(void)color;(void)key;(void)flags;assert(0);
}
int main(void){
 void *mem=mmap((void *)(uintptr_t)FB0,0x570000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);assert(mem!=(void *)-1);
 memcpy((void *)(uintptr_t)TILES,kit_atlas,KIT_ATLAS_BYTES);
 const int xs[]={-25,-12,-1,0,1,3,12,317,632,639,640,651,664};
 const int ys[]={-25,-12,-1,0,1,12,175,349,359,360,371,384};
 unsigned cases=0;kg.cam_x=1280;kg.cam_y=1420;
 for(unsigned type=0;type<2;type++)for(unsigned ix=0;ix<sizeof(xs)/sizeof(xs[0]);ix++)for(unsigned iy=0;iy<sizeof(ys)/sizeof(ys[0]);iy++)for(unsigned frac=0;frac<256;frac+=73){
  for(unsigned i=0;i<W*H;i++)REG(FB0+i*4)=REG(FB1+i*4)=0xff000000u|((i*127u)&0xffffffu);
  KDrop d={(kg.cam_x+xs[ix])*KQ+(int)frac,(kg.cam_y+ys[iy])*KQ+255-(int)frac,40,1,(uint8_t)type,0};
  software=1;drop_sprite(FB0,&d);software=0;drop_sprite(FB1,&d);
  assert(!memcmp((void *)(uintptr_t)FB0,(void *)(uintptr_t)FB1,W*H*4));cases++;
 }
 printf("PASS: %u actual-render XP cases, both colors, clipping, offscreen and subpixel positions; %u cached commands\n",cases,commands);
 munmap(mem,0x570000);
}
