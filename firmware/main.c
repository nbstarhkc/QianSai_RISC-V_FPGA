#include <stdint.h>
#include "soc.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define B(o) REG(IO_APB_SLAVE_0_INPUT+(o))
#define V(o) REG(IO_APB_SLAVE_0_INPUT+0x100u+(o))
#define M(o) REG(0xf9000e00u+(o))
#define FB0 0x00100000u
#define FB1 0x00230000u
#define SPRITE 0x00360000u
#define STRIDE 2560u
#define BG 0xff202830u
static uint32_t tick(void) { return REG(SYSTEM_CLINT_CTRL+0xbff8u); }
static void barrier(void) { __asm__ volatile("fence iorw,iorw":::"memory"); }
static void sync_cache(void) {
 __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
 (void)REG(SPRITE); barrier();
}
static void putc_(char c) {
 while(((REG(SYSTEM_UART_0_IO_CTRL+4)>>16)&255)==0) {}
 REG(SYSTEM_UART_0_IO_CTRL)=(uint32_t)c;
}
static void puts_(const char *s) { while(*s) putc_(*s++); }
static void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
static void report(const char *s,uint32_t v) { puts_(s); hex(v); puts_("\r\n"); }
static void fail(uint32_t code) {
 M(0)=0xdead0000|code; report("FAIL=",code);
 for(;;) {}
}
static void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t color) {
 B(8)=2; B(12)=op; B(16)=src; B(20)=dst; B(24)=w; B(28)=h;
 B(32)=256; B(36)=STRIDE; B(40)=color;
 barrier(); B(8)=1;
 uint32_t t=tick();
 while(!(B(4)&2)) if((uint32_t)(tick()-t)>200000000) fail(3);
 if(B(4)&4) fail(0x100|B(0x34));
}
static void fill(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c) {
 blit(1,SPRITE,fb+y*STRIDE+x*4,w,h,c);
}
static void present(uint32_t fb) {
 V(8)=fb; barrier(); V(12)=1;
 uint32_t t=tick();
 while(V(4)&2) if((uint32_t)(tick()-t)>100000000) fail(4);
 if(V(16)!=fb) fail(5);
}
static uint32_t sprite_pixel(uint32_t x,uint32_t y) {
 // A 64x64 bitmap with a white border, four colored tiles and a white cross.
 if(x<3 || y<3 || x>=61 || y>=61) return 0xfff4f7f9;
 if(x>=29 && x<35) return 0xfff4f7f9;
 if(y>=29 && y<35) return 0xfff4f7f9;
 if(y<32) return x<32 ? 0xffec5262 : 0xff40c8a0;
 return x<32 ? 0xff40a4ef : 0xfff5ca45;
}
void main(void) {
 M(0)=0x12340001;
 REG(SYSTEM_UART_0_IO_CTRL+8)=107; REG(SYSTEM_UART_0_IO_CTRL+12)=7;
 puts_("\r\nSapphire DDR BitBlt HDMI 640x480\r\n");
 if(B(0)!=0x424c5431 || V(0)!=0x56494431) fail(1);
 uint32_t t=tick();
 while(!(B(4)&8) || !(V(4)&4)) if((uint32_t)(tick()-t)>200000000) fail(2);
 for(uint32_t y=0;y<64;y++) for(uint32_t x=0;x<64;x++)
  REG(SPRITE+y*256+x*4)=sprite_pixel(x,y);
 sync_cache();
 uint32_t front=FB1, back=FB0, frame=0;
 uint32_t old_x0=320,old_x1=320;
 int x=320,dx=4;
 for(uint32_t fb=FB0;fb<=FB1;fb+=FB1-FB0) {
  fill(fb,0,0,640,480,BG);
  fill(fb,0,0,640,8,0xff40c8a0);
  fill(fb,0,472,640,8,0xff40a4ef);
  fill(fb,300,32,4,416,0xff53616d);
  blit(2,SPRITE,fb+208*STRIDE+116*4,64,64,0);
 }
 for(;;) {
  uint32_t *old=back==FB0 ? &old_x0 : &old_x1;
  fill(back,*old,208,64,64,BG);
  blit(2,SPRITE,back+208*STRIDE+(uint32_t)x*4,64,64,0);
  sync_cache();
  for(uint32_t y=0;y<64;y++) for(uint32_t col=0;col<64;col++)
   if(REG(back+(208+y)*STRIDE+((uint32_t)x+col)*4)!=sprite_pixel(col,y)) fail(6);
  *old=(uint32_t)x;
  present(back);
  front=back; back=front==FB0 ? FB1 : FB0;
  frame++;
  M(0)=0x600dc0de; M(4)=frame; M(8)=V(0x14); M(12)=V(0x18); M(16)=V(0x1c); M(20)=front;
  if(frame==1 || (frame%120)==0) {
   report("PRESENT frame=",frame); report("SCAN frames=",V(0x14));
   report("UNDERFLOW lines=",V(0x18)); report("AXI errors=",V(0x1c));
   puts_("COPY VERIFIED; HDMI RUNNING\r\n");
  }
  x+=dx;
  if(x>=560) { x=560; dx=-4; }
  if(x<=320) { x=320; dx=4; }
 }
}
