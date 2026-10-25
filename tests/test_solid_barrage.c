#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "../firmware/solid_barrage.c"
static unsigned fill_commands;
void blit_batch_begin(void){}
void blit_batch_end(void){}
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c){
 assert(x+w<=W&&y+h<=H);fill_commands++;
 for(unsigned row=0;row<h;row++)for(unsigned col=0;col<w;col++)
  REG(fb+(y+row)*STRIDE+(x+col)*4u)=c;
}
int main(void){
 void *mem=mmap((void *)(uintptr_t)FB0,0x570000,PROT_READ|PROT_WRITE,
  MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0);assert(mem!=MAP_FAILED);
 for(unsigned size=1;size<=16;size*=2){
  solid_init(513,size);uint32_t initial=solid_hash(513);
  for(unsigned i=0;i<70;i++)solid_step(513,size);
  uint32_t final=solid_hash(513);assert(final!=initial);
  memset((void *)(uintptr_t)FB0,0x55,W*H*4u);fill_commands=0;solid_draw(FB0,513,size,0);
  assert(fill_commands==514);
  solid_init(513,size);assert(solid_hash(513)==initial);
  for(unsigned i=0;i<70;i++)solid_step(513,size);
  assert(solid_hash(513)==final);
  memset((void *)(uintptr_t)FB1,0x77,W*H*4u);solid_draw(FB1,513,size,1);
  assert(!memcmp((void *)(uintptr_t)FB0,(void *)(uintptr_t)FB1,W*H*4u));
  for(unsigned i=0;i<W*H;i++)assert(REG(FB0+i*4u)==SOLID_BG||REG(FB0+i*4u)==SOLID_FG);
 }
 solid_init(SOLID_CAP,16);
 for(unsigned frame=0;frame<130;frame++){
  solid_step(SOLID_CAP,16);
  for(unsigned i=0;i<SOLID_CAP;i++){
   assert(solid_bullets[i].x>=0&&solid_bullets[i].x<=W-16);
   assert(solid_bullets[i].y>=0&&solid_bullets[i].y<=H-16);
  }
 }
 SolidResult r={0};r.work=1666667ull*60;assert(solid_pass(&r));
 r.miss=1;assert(!solid_pass(&r));r.miss=0;r.work+=60;assert(!solid_pass(&r));
 puts("Solid bullets: five sizes, deterministic 70-step replay, all pixels CPU/FILL equal, 65536-object bounds and pass criterion PASS");
 return 0;
}
