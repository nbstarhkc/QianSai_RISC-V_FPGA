/* Hardware services: UART, engine driver, cache control, frame dump.
   Everything here talks to registers; no game logic lives in this file. */
#include "game.h"

uint32_t tick(void) { return REG(SYSTEM_CLINT_CTRL+0xbff8u); }
void barrier(void) { __asm__ volatile("fence iorw,iorw":::"memory"); }
/* Efinity's Sapphire D-cache writeback (the 0x500f custom instruction, same as the
   official lwip flush_data_cache). A plain fence does NOT clean dirty lines, so CPU
   writes to sprite tiles or the HUD would sit in the D-cache while the engine
   and scanout read DDR, making sprites appear as flat blobs. */
void sync_cache(void) {
 __asm__ volatile("fence iorw,iorw\n.word 0x500f\nfence iorw,iorw":::"memory");
}

/* Phase reports are queued and drained while waiting for the next VBlank.
   UART never extends a rendered frame just to print telemetry. Boot diagnostics
   and frame transfers remain synchronous. A whole report has < 1 KiB of text. */
#define TX_SIZE 2048u
static char tx_ring[TX_SIZE];
static uint32_t tx_read,tx_write,tx_async;
void uart_service(void) {
 uint32_t free=(U(4)>>16)&255u;
 while(free && tx_read!=tx_write) {
  U(0)=(uint8_t)tx_ring[tx_read];tx_read=(tx_read+1u)&(TX_SIZE-1u);free--;
 }
}
void uart_drain(void) { while(tx_read!=tx_write) uart_service(); }
int telemetry_begin(void) {
 uart_service();
 if(tx_read!=tx_write) return 0; /* defer an entire report, never truncate one */
 tx_async=1;return 1;
}
void telemetry_end(void){tx_async=0;uart_service();}
void putc_(char c) {
 if(tx_async) {
  uint32_t next=(tx_write+1u)&(TX_SIZE-1u);
  /* The fixed-size phase record fits TX_SIZE. Reaching this branch is a bug. */
  if(next==tx_read) { M(0)=0xdead0701u;for(;;){} }
  tx_ring[tx_write]=c;tx_write=next;return;
 }
 uart_drain();
 while(((U(4)>>16)&255u)==0) {} U(0)=(uint8_t)c;
}
void puts_(const char *s) { while(*s) putc_(*s++); }
void hex(uint32_t v) { for(int n=28;n>=0;n-=4) putc_("0123456789abcdef"[(v>>n)&15]); }
void report(const char *s,uint32_t v) { puts_(s); hex(v); puts_("\r\n"); }
void fail(uint32_t code) { tx_async=0; uart_drain(); M(0)=0xdead0000u|code; report("FAIL=",code); for(;;) {} }
/* PC verification link: 'P' streams the presented frame as 160x120 RGB332.
   The host reassembles it (scaled x4) into a BMP so the image can be inspected. */
/* PC verification link: stream the presented framebuffer at NATIVE resolution
   as RGB332, one band of BAND rows per record. The CPU is blocked here for the
   whole transfer, and the engine only ever draws into the other buffer, so the
   front buffer is a stable, tear-free snapshot. Banding keeps a single dropped
   UART byte from costing more than one band (each record carries its own sum):
     "FRM2" W(2) H(2) band(1) nbands(1) band_h(2) <w*band_h bytes> sum(8 hex) CRLF
   Full 640x360 at 230400 baud is ~10 s; the host stitches the bands. This is a
   VERIFICATION tool ('P'), not a live view - normal play runs on the HDMI monitor
   and needs no image uplink at all. */
#define GRAB_BAND 72u
void send_frame(void) {
 uint32_t front=V(0x10);
 /* CRITICAL: the CPU reads the framebuffer through its D-cache while the engine
    writes DDR directly, so without this flush the CPU returns STALE cached lines
    and the dumped frame looks clean even when DDR holds the artifact. A board
    probe proved it: the CPU kept reading its own earlier value after the engine
    overwrote the same word. Flush/invalidate before reading DDR. */
 sync_cache(); barrier();
 /* Audit the SAME frame we are about to stream, before the CPU touches anything
    else, so the reported pixel coordinates and the dumped image agree. */
 { uint32_t orb,wr,fx,fy,wc,wn;
   uint32_t bad=audit_full(front,&orb,&wr,&fx,&fy,&wc,&wn);
   report("AUDIT total=",bad);
   report("  orphan=",orb);
   report("  wrong=",wr);
   report("  at=",(fx<<16)|(fy&0xffffu));
   /* worst column + its orphan count: a vertical stripe reads out here directly */
   report("  worst_col=",wc);
   report("  worst_col_orphans=",wn);
 }
 uint32_t nbands=H/GRAB_BAND;
 for(uint32_t b=0;b<nbands;b++) {
  uint32_t sum=0;
  puts_("\r\nFRM2");
  putc_((char)(W&255u)); putc_((char)((W>>8)&255u));
  putc_((char)(H&255u)); putc_((char)((H>>8)&255u));
  putc_((char)b); putc_((char)nbands);
  putc_((char)(GRAB_BAND&255u)); putc_((char)((GRAB_BAND>>8)&255u));
  for(uint32_t by=0;by<GRAB_BAND;by++) {
   uint32_t y=b*GRAB_BAND+by;
   for(uint32_t x=0;x<W;x++) {
    uint32_t px=REG(front+y*STRIDE+x*4u);
    uint8_t v=(uint8_t)(((px>>16)&0xE0u)|((px>>11)&0x1Cu)|((px>>6)&0x03u));
    sum+=v; putc_((char)v);
   }
  }
  hex(sum); puts_("\r\n");
 }
}

/* Ordered hardware queue: CPU prepares the next commands while DMA runs. */
static uint32_t queue_present, queue_batch, queue_cycles;
uint32_t affine_present,affine_uncached;
static uint32_t cfg_shadow[37],cfg_valid[2],affine_dirty;
static void config(unsigned address,uint32_t value){
 unsigned i=address>>2,bit=1u<<(i&31u);
 if(!queue_present || !(cfg_valid[i>>5]&bit) || cfg_shadow[i]!=value){
  B(address)=value;cfg_shadow[i]=value;cfg_valid[i>>5]|=bit;
 }
}
void blit_fence(void) {
 if(!queue_present) return;
 uint32_t t=tick();
 while(B(0x58)&0x11fu) {
  if(B(0x58)&0x200u) fail(0x200u|B(0x68));
  if(tick()-t>200000000u) fail(6);
 }
 if(B(0x58)&0x200u) fail(0x200u|B(0x68));
 uint32_t c=B(0x60); eng_cycles+=c-queue_cycles; queue_cycles=c;
}
void blit_queue_init(void) {
 affine_present=B(0x4c)==0x41464631u;affine_dirty=1;cfg_valid[0]=cfg_valid[1]=0;
 queue_present=B(0x50)==0x51424c31u;
 if(queue_present){ B(0x54)=1;queue_cycles=B(0x60); }
 report("queue=",queue_present);report("affine=",affine_present);
}
void blit_batch_begin(void){queue_batch=1;}
void blit_batch_end(void){blit_fence();queue_batch=0;}

uint32_t eng_cycles;                           /* engine-busy clock total */
volatile uint32_t grab_req;                    /* host frame-dump request */
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
          uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags) {
 if(!queue_present) B(8)=2;
 config(0x0c,op);config(0x10,src);config(0x14,dst);config(0x18,w);config(0x1c,h);
 config(0x20,ss);config(0x24,ds);config(0x28,color);config(0x40,key);config(0x44,flags);
 barrier();
 if(queue_present) {
  uint32_t start=tick();
  while((B(0x58)&31u)==16u) {
   if(B(0x58)&0x200u) fail(0x200u|B(0x68));
   if(tick()-start>200000000u)fail(6);
  }
  if(B(0x58)&0x200u) fail(0x200u|B(0x68));
  B(0x5c)=1;
  if(!queue_batch)blit_fence();
  return;
 }
 B(8)=1;
 uint32_t t=tick();
 while(!(B(4)&2)) if((uint32_t)(tick()-t)>200000000u) {
  report("BLT timeout op=",op); report(" src=",src); report(" dst=",dst);
  report(" wh=",(w<<16)|h); report(" ssds=",(ss<<16)|ds); fail(3);
 }
 if(B(4)&4) {
  uint32_t code=B(0x34);
  report("BLT err op=",op); report(" src=",src); report(" dst=",dst);
  report(" wh=",(w<<16)|h); report(" ssds=",(ss<<16)|ds);
  /* Dump what the ENGINE actually holds. If these differ from the arguments above,
     the config write was rejected (e.g. the engine was still busy) and the check ran
     on stale values; if they match, the checker itself rejected a legal rectangle. */
  report(" ERRC=",code); report(" status=",B(4));
  report("  cfg_op=",B(0x0c)); report(" cfg_src=",B(0x10)); report(" cfg_dst=",B(0x14));
  report(" cfg_wh=",(B(0x18)<<16)|B(0x1c));
  report(" cfg_ssds=",(B(0x20)<<16)|B(0x24));
  report(" cfg_keyfl=",(B(0x40)<<16)|B(0x44));
  fail(0x100u|code);
 }
 eng_cycles+=B(0x2c);
}
/* Tile blits go through render.c's draw_tile, which crops to each tile's measured
   ink box, so there is no "draw a whole tile" helper left to expose here. */
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c) {
 blit(OP_FILL,TILES,fb+y*STRIDE+x*4,w,h,4,STRIDE,c,0,0);
}
/* swap the presented frame at the next VBlank and verify the swap took */
void present(uint32_t fb) {
 blit_fence();
 V(8)=fb; barrier(); V(0x0c)=1;
 uint32_t t=tick();
 while(V(4)&2) { uart_service(); if((uint32_t)(tick()-t)>100000000u) fail(4); }
 if(V(0x10)!=fb) fail(5);
}

void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 config(0x70,((uint32_t)a->th<<16)|a->tw);config(0x74,(uint32_t)a->u);config(0x78,(uint32_t)a->v);
 config(0x7c,(uint32_t)a->du);config(0x80,(uint32_t)a->dv);config(0x84,(uint32_t)a->ru);config(0x88,(uint32_t)a->rv);
 config(0x8c,tint);config(0x90,add);
 blit(4,src,fb+a->y*STRIDE+a->x*4u,a->w,a->h,0,STRIDE,0,0,(affine_uncached||affine_dirty)?256u:0u);affine_dirty=0;
}
