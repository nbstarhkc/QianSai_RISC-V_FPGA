/* Hardware services: UART, engine driver, cache control, frame dump.
   Everything here talks to registers; no game logic lives in this file. */
#include "game.h"
#include "tile.h"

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
#define TX_SIZE 4096u
static char tx_ring[TX_SIZE] KDDR;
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
__attribute__((section(".text.ddr"))) void fail(uint32_t code) { tx_async=0; uart_drain(); M(0)=0xdead0000u|code; report("FAIL=",code); for(;;) {} }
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
__attribute__((section(".text.ddr"))) void send_frame(void) {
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
uint32_t affine_present,affine_uncached,row_pipeline=1;
uint32_t background_pipeline;
uint32_t read_pipe2;            /* RDP2: two outstanding affine background reads */
uint32_t no_midfence=1;         /* 1: non-blocking phase samples keep the 16-deep ordered queue saturated */
uint32_t write_pipe2;           /* WRP2: two outstanding non-fill write bursts */
uint32_t dual_sample;           /* flag13: affine sampler issues two pixels per clock */
static uint32_t cfg_shadow[37] KDDR,cfg_valid[2] KDDR;   /* legacy APB cfg path only; ring DMA bypasses it */
static uint32_t affine_dirty;
/* Call after fenced CPU texture uploads. Reloading any affine texture clears
 * every hardware cache tag, including sources reused by another game. */
__attribute__((section(".text.ddr"))) void blit_textures_changed(void){affine_dirty=1;}
/* DDR command ring: descriptors live in cached DDR (.ddr_bss). The fetcher is a
   continuous circular DMA: software programs 0xb0=base once and raises the
   absolute producer tail (0xb4) after cleaning; hardware wraps over SLOTS and
   drains itself with no per-batch kick/join. SLOTS must be a power of two and
   match RING_SLOTS_HW in blit_queue.v.
   Sparse layout: each slot occupies a full 4 KiB page (only the first 80 B used)
   so all 16 slots alias the SAME sets of the 4 KiB 1-way D-cache; the streaming
   ring then costs just 5 cache lines instead of evicting the game working set.
   The hardware computes slot addresses as base + slot*4096. */
/* Depth matches RING_SLOTS_HW in blit_queue.v. 64 sparse slots keep the CPU
   from blocking on the engine during command-heavy scenes (rRootage); the
   array is NOLOAD and lives in the 5 MiB DDR window with the application. */
/* 2026-09-30 (unified SoC): the ring is PACKED now - 80 B slots back to back -
   because its producer can also be the GPU front end, which writes over AXI and
   has no D-cache to alias. RING_SLOTS_HW in blit_queue.v is 2048 and the
   hardware computes base + slot*80, so the array stride must be 80 B. The old
   sparse 4 KiB layout (and its cache-aliasing rationale) is gone. */
#define RING_SLOTS 2048u               /* mask = SLOTS-1; matches RING_SLOTS_HW */
/* Software back-pressure limit. The hardware ring is 64 slots; lowering this
   only makes the CPU stall sooner, which is a safe way to measure how much the
   remaining ring wait costs before paying for a deeper ring in RTL. */
uint32_t ring_sw_slots=RING_SLOTS;
/* How many commands are batched before the tail is published to the fetcher.
   This used to equal the ring size (64), which meant the engine stayed idle
   until the CPU had produced a whole ring - about 2.5 ms of the frame - and it
   also deadlocked any software limit below the ring size. Publishing every 16
   commands costs one extra whole-cache flush per batch (~1.3 us measured). */
uint32_t ring_publish=256u;  /* 1 flush/64 cmds; 16 was 4x more full-cache writebacks on explosion frames */
static uint32_t ring_buf[RING_SLOTS][20]     /* 80 B per descriptor slot */
 __attribute__((section(".ddr_bss"),aligned(16)));
/* Ring bookkeeping and the command counter are read-modify-written once per
   submitted command, so they live in on-chip .bss rather than .ddr_bss: the
   ring publishes a whole-D-cache flush every RING_SLOTS commands, and a dirty
   DDR line here was written back and then re-fetched from DDR every round.
   blit_queue_init/ring_toggle set them (nothing relies on a static value). */
static uint32_t ring_present,ring_on;
static uint32_t r_submitted;  /* abs produced */
/* unified SoC: the GPU front end appends its own descriptors to this ring, so it
   needs the base address and must be able to advance the producer tail. */
uint32_t blit2_tail(void){ return r_submitted; }
void blit2_advance(uint32_t n){ r_submitted += n; }
uint32_t blit2_ring_base(void){ return (uint32_t)(uintptr_t)&ring_buf[0][0]; }
static uint32_t r_reclaimed;  /* abs completed (rel r_base) */
static uint32_t r_cleaned;    /* abs cleaned+pushed tail */
static uint32_t r_base;
static void ring_flush_all(void);     /* forward: used by blit_fence above */
/* Absolute command count for the legacy APB submit path.  The frame scheduler
   uses the same completion counter as the ring, so a frame ticket remains
   meaningful when a diagnostic switches between the two paths. */
static uint32_t queue_submitted;
/* Command count only (no per-command timing: mtime reads perturbed the hot
   submit path by several ms). */
uint32_t blit_cmds;
/* Diagnostics: how often the ring publishes a whole-D-cache flush, and how
   often a producer stalls because all 16 slots were still executing. */
uint32_t ring_flushes,ring_stalls;
uint32_t ring_flush_ticks;   /* CLINT ticks spent in the whole-D-cache publish */
/* RRFG（2026-09-28）：上一帧 ticket 等待累计（ticks）/次数——telemetry 打均值后清零。 */
uint32_t g_bfw_ticks, g_bfw_n;
uint32_t frame_sched_publish_ticks;
uint32_t frame_sched_wait_ticks;
uint32_t frame_sched_frames;
uint32_t frame_sched_stalls;
static uint32_t frame_ticket_last;
static void config(unsigned address,uint32_t value){
 unsigned i=address>>2,bit=1u<<(i&31u);
 if(!queue_present || !(cfg_valid[i>>5]&bit) || cfg_shadow[i]!=value){
  B(address)=value;
  cfg_shadow[i]=value;cfg_valid[i>>5]|=bit;
 }
}
/* Inlined, identical dedup as config(): the nine affine matrix registers are
   written on every sprite, so eliminating the call/ret pipeline flushes is a
   strict-equivalent speedup (same shadow compare, same MMIO stores). */
static inline void cfg(unsigned address,uint32_t value){
 unsigned i=address>>2,bit=1u<<(i&31u);
 if(!queue_present || !(cfg_valid[i>>5]&bit) || cfg_shadow[i]!=value){
  B(address)=value;
  cfg_shadow[i]=value;cfg_valid[i>>5]|=bit;
 }
}
void blit_fence(void) {
 if(tile_recording)return;
 if(!queue_present) return;
 if(ring_present&&ring_on){ ring_flush_all(); return; }
 uint32_t t=tick();
 while(B(0x58)&0x11fu) {
  if(B(0x58)&0x200u) fail(0x200u|B(0x68));
  if(tick()-t>200000000u) fail(6);
 }
 if(B(0x58)&0x200u) fail(0x200u|B(0x68));
 uint32_t c=B(0x60); eng_cycles+=c-queue_cycles; queue_cycles=c;
}
/* Non-blocking phase bookkeeping: settle the cumulative engine-cycle counter up
   to the commands already completed, without draining the ordered queue. The
   queue executes descriptors serially (a descriptor pops only after the prior
   one reports done), so cross-command WAR ordering still holds without a fence.
   In-flight tail commands are accounted to the next phase; blit_batch_end's fence
   settles the exact frame total. */
void blit_sample(void) {
 if(tile_recording)return;
 if(!queue_present) return;
 uint32_t c=B(0x60); eng_cycles+=c-queue_cycles; queue_cycles=c;
}
__attribute__((section(".text.ddr"))) void blit_queue_init(void) {
 tile_present=B(0xa4)==0x54494c31u;
 background_pipeline=B(0xa0)==0x42475031u;
 read_pipe2=B(0xa8)==0x52445032u;   /* RDP2 present: default to two-in-flight */
 write_pipe2=B(0xac)==0x57525032u;  /* WRP2 present: default to two outstanding writes */
 /* Flag13 is ignored by older bitstreams, so enabling it unconditionally is
    backward compatible: a bit without the dual sampler behaves as before. */
 dual_sample=1;
 row_pipeline=B(0x9c)==0x50495034u;
 affine_present=B(0x4c)==0x41464631u;affine_dirty=1;cfg_valid[0]=cfg_valid[1]=0;
 queue_present=B(0x50)==0x51424c31u;
  if(queue_present){
  B(0x54)=1;queue_cycles=B(0x60);
  queue_submitted=B(0x64);
  ring_present=B(0xbc)==0x46455431u;     /* "FET1": DDR command fetch available */
  ring_on=ring_present;                  /* default to ring; ';' toggles A/B at runtime */
  if(ring_present){
   B(0xb0)=(uint32_t)(uintptr_t)&ring_buf[0][0]; barrier();
   /* f_tail/f_got are absolute fetch counts that survive a CPU reset (they only
      clear on FPGA reconfigure). On a warm reboot they hold large prior values,
      so drain any published-but-unfetched descriptors, then realign the software
      counters to the hardware's absolute position instead of assuming zero. */
   uint32_t wt=tick();
   while((B(0xb4)&0xffu)!=0u){ if(B(0x58)&0x200u)break; if(tick()-wt>100000000u)break; }
   uint32_t g=B(0xb8);
   r_submitted=r_cleaned=r_reclaimed=g;
   r_base=B(0x64)-g;
   B(0xb4)=g; barrier();                 /* tail==got, quiescent; grows from here */
  } else { r_submitted=r_reclaimed=r_cleaned=0; r_base=B(0x64); }
 }
 report("queue=",queue_present);report("ring=",ring_present);report("affine=",affine_present);
}
void blit_batch_begin(void){queue_batch=1;}
void blit_batch_end(void){blit_fence();queue_batch=0;}

/* -------------------------------------------------------------------------
 * Explicit frame submission.
 *
 * The historical blit_batch_end() is intentionally a blocking compatibility
 * call: several ports use it between batches whose ordering is observable.
 * A frame boundary has different semantics.  It publishes the final cached
 * descriptors and returns a monotonically increasing completion ticket while
 * allowing the CPU to continue recording another frame.  The caller waits
 * only when it needs to reuse a target buffer or hand that buffer to scanout.
 * The high bit identifies the DDR-fetch ring; APB completion counts occupy the
 * remaining range.  This keeps the ticket self-contained across the two paths.
 * ------------------------------------------------------------------------- */
#define FRAME_TICKET_RING 0x80000000u
/* Unified SoC: a game layer may need to append its own descriptors to the ring
   right before the frame is published (rRootage's GPU front-end elements). The
   hook keeps this hardware layer free of game-specific code. */
void (*blit_pre_submit_hook)(void);
uint32_t blit_frame_submit(void){
 /* z-order(2026-10-01):元素经前端 fe 口进引擎,必须在 CPU 本帧描述符之后,
   所以先把已产出的描述符全部发布进 ring,让前端 fe 口的 f_tail==f_got 门先放开。 */
 if (blit_pre_submit_hook) { sync_cache(); barrier(); B(0xb4)=r_submitted; barrier(); blit_pre_submit_hook(); } if(tile_recording || !queue_present){ queue_batch=0; frame_ticket_last=0; return 0; }
 queue_batch=0;
 if(ring_present&&ring_on){
  if(r_cleaned!=r_submitted){
   uint32_t t=tick();
   sync_cache(); barrier(); B(0xb4)=r_submitted; barrier();
   r_cleaned=r_submitted; ring_flushes++; ring_flush_ticks+=tick()-t;
   frame_sched_publish_ticks+=tick()-t;
  }
  frame_ticket_last=FRAME_TICKET_RING | (r_base+r_submitted);
 } else {
  /* APB descriptors are visible as soon as the last submit handshake returns.
     queue_submitted is seeded from B(0x64), so the ticket is comparable with
     the hardware's cumulative completion counter after a warm reboot. */
  barrier();
  frame_ticket_last=queue_submitted;
 }
 frame_sched_frames++;
 return frame_ticket_last;
}
uint32_t blit_frame_ticket(void){ return frame_ticket_last; }
void blit_frame_wait(uint32_t ticket){
 if(!ticket || !queue_present) return;
 uint32_t t=tick();
 if(ticket&FRAME_TICKET_RING){
  uint32_t target=ticket&~FRAME_TICKET_RING;
  if((int32_t)(B(0x64)-target)<0) frame_sched_stalls++;
  while((int32_t)(B(0x64)-target)<0){
   if(B(0x58)&0x200u) fail(0x200u|B(0x68));
   if(tick()-t>200000000u) fail(10);
  }
  { uint32_t done=B(0x64)-r_base; if(done>r_submitted)done=r_submitted; if(done>r_reclaimed) r_reclaimed=done; }
 } else {
  if((int32_t)(B(0x64)-ticket)<0) frame_sched_stalls++;
  while((int32_t)(B(0x64)-ticket)<0){
   if(B(0x58)&0x200u) fail(0x200u|B(0x68));
   if(tick()-t>200000000u) fail(11);
  }
 }
 frame_sched_wait_ticks+=tick()-t;
 uint32_t c=B(0x60); eng_cycles+=c-queue_cycles; queue_cycles=c;
}
/* Correctness-first helper for callers that have no spare point between frame
   submission and display. It makes the dependency explicit and is the place
   to replace with a hardware completion/vblank handshake in the next stage. */
uint32_t present_after(uint32_t fb,uint32_t ticket){
 blit_frame_wait(ticket);
 return present(fb);
}

/* ============================ DDR command ring ============================
   The Sapphire CPU exposes the blit engine over a single non-bursting APB slave,
   so the old path paid ~10 register stores plus a doorbell (and a status read)
   per command - roughly 1432 cycles just to submit one, which on its own capped
   the frame rate near 34 FPS while the engine can sustain ~53. When the hardware
   exposes a command FETCH unit (signature "FET1" at 0xbc), the firmware instead
   lays each 20-word (80-byte) descriptor contiguously in cached DDR, then sends
   one doorbell per batch; a dedicated 128-bit AXI read master bursts them into
   the same command FIFO. Descriptor word indices match cfg_addr()/FIFO pack.
   The ring is producer/consumer indexed: a slot is reusable only once the engine
   has completed the command, so a descriptor can never be overwritten in flight. */
/* All ring machinery lives in DDR text: it is a sequential submit path that stays
   warm in I-cache, while keeping the on-chip hot section free for the render loop. */
/* This core only implements the whole-D-cache flush custom instruction
   (0x500f with rs1=0); the addressed-line variant is NOT decoded in the netlist,
   so there is no cheap per-descriptor clean. The sparse ring makes the whole-cache
   flush cheap anyway: the descriptors alias 5 cache lines and the game working set
   owns the other ~96%, so writeback/invalidate touches little ring data and the
   hot state is reloaded from a small, non-conflicting set of lines. */
/* Reserve the next slot, applying back-pressure against the 16-slot ring. A slot
   is reusable only once the engine has completed the command, so a descriptor is
   never overwritten while in flight. This wait overlaps engine execution. */
__attribute__((section(".text.ddr")))
static uint32_t* ring_slot(void){
 uint32_t limit=ring_sw_slots?ring_sw_slots:RING_SLOTS;
 if(limit>RING_SLOTS)limit=RING_SLOTS;
 if(r_submitted-r_reclaimed >= limit){
  uint32_t t=tick();
  ring_stalls++;
  /* The readable progress counter is the only value that must be polled
     tightly; a peripheral read costs ~16 cycles idle but becomes very
     expensive while the engine is saturating DDR (measured on rRootage:
     two reader accesses plus a timer read per spin dominated the stall).
     Keep the fault and timeout checks, but sample them every 8th spin. */
  uint32_t spins=0;
  while(r_submitted-r_reclaimed >= limit){
   uint32_t done=B(0x64)-r_base;
   if(done>r_submitted)done=r_submitted;
   if(done>r_reclaimed)r_reclaimed=done;
   if(!(++spins&7u)){
    if(B(0x58)&0x200u) fail(0x200u|B(0x68));
    if(tick()-t>200000000u) fail(8);
   }
  }
  stage_eng[0]+=tick()-t;   /* diag: cycles stalled waiting for a free ring slot */
 }
 return &ring_buf[r_submitted & (RING_SLOTS-1u)][0];
}
/* Finish one descriptor. Once a full round of 16 is built, write D-cache back to
   DDR (the sparse slots alias only 5 lines) and publish the absolute tail; the
   continuous fetcher drains those 16 while the CPU builds the next round. */
__attribute__((section(".text.ddr")))
static void ring_commit(void){
 r_submitted++;
 uint32_t pub=ring_publish?ring_publish:RING_SLOTS;
 if(pub>RING_SLOTS)pub=RING_SLOTS;
 if((r_submitted & (pub-1u))==0u){
  uint32_t t=tick();
  sync_cache(); barrier();
  B(0xb4)=r_submitted; barrier();
  r_cleaned=r_submitted;
  ring_flushes++;
  ring_flush_ticks+=tick()-t;
 }
}
/* Frame fence: the tail is already current; wait for the engine to finish every
   command produced this frame (matches the legacy APB blit_fence ordering). */
__attribute__((section(".text.ddr")))
static void ring_flush_all(void){
 if(r_cleaned!=r_submitted){
  uint32_t t=tick();
  sync_cache(); barrier(); B(0xb4)=r_submitted; barrier(); r_cleaned=r_submitted;
  ring_flushes++; ring_flush_ticks+=tick()-t;
 }
 uint32_t target=r_base+r_submitted,t=tick();
 /* 元素也推高完成计数 → 用有符号比较,避免 overshoot 后永不相等 */
 while((int32_t)(B(0x64)-target)<0){
  if(B(0x58)&0x200u) fail(0x200u|B(0x68));
  if(tick()-t>200000000u){
   report(" f_tg=",target);report(" f_cp=",B(0x64));report(" f_st=",B(0x58));
   report(" f_b4=",B(0xb4));report(" f_b8=",B(0xb8));
   report(" f_sub=",r_submitted);report(" f_cln=",r_cleaned);report(" f_rec=",r_reclaimed);
   fail(9);
  }
 }
 r_reclaimed=r_submitted; r_cleaned=r_submitted;
 uint32_t c=B(0x60); eng_cycles+=c-queue_cycles; queue_cycles=c;
}
/* Descriptor builders (cold, DDR text). The hot blit()/blit_affine() reduce to one call. */
__attribute__((section(".text.ddr")))
static void ring_emit_blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                           uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags){
 uint32_t* s=ring_slot();
 s[0]=op;s[1]=src;s[2]=dst;s[3]=w;s[4]=h;s[5]=ss;s[6]=ds;
 s[7]=color;s[8]=key;s[9]=flags;s[10]=burst_cap;
 s[11]=0;s[12]=0;s[13]=0;s[14]=0;s[15]=0;s[16]=0;s[17]=0;s[18]=0;s[19]=0;
 ring_commit(); blit_cmds++;
 if(!queue_batch)blit_fence();
}
__attribute__((section(".text.ddr")))
static void ring_emit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 uint32_t stride=fb==TILE_BASE?TILE_STRIDE:STRIDE;
 uint32_t flags=(affine_uncached||affine_dirty)?256u:0u;
 flags|=row_pipeline?0u:512u;
  flags|=background_pipeline?0u:1024u;
  flags|=read_pipe2?2048u:0u;
  flags|=write_pipe2?4096u:0u;
  flags|=dual_sample?8192u:0u;
 uint32_t* s=ring_slot();
 s[0]=4u;s[1]=src;s[2]=fb+a->y*stride+a->x*4u;s[3]=a->w;s[4]=a->h;
 s[5]=0u;s[6]=stride;s[7]=0u;s[8]=0u;s[9]=flags;s[10]=burst_cap;
 s[11]=((uint32_t)a->th<<16)|(uint32_t)a->tw;
 s[12]=(uint32_t)a->u;s[13]=(uint32_t)a->v;s[14]=(uint32_t)a->du;s[15]=(uint32_t)a->dv;
 s[16]=(uint32_t)a->ru;s[17]=(uint32_t)a->rv;s[18]=tint;s[19]=add;
 ring_commit(); blit_cmds++; affine_dirty=0;
 if(!queue_batch)blit_fence();
}

uint32_t eng_cycles;                           /* engine-busy clock total */
volatile uint32_t grab_req;                    /* host frame-dump request */
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
          uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags) {
 if(tile_recording&&tile_record_blit(op,src,dst,w,h,ss,ds,color,key,flags))return;
 flags|=row_pipeline?0u:512u;
 flags|=background_pipeline?0u:1024u;
 flags|=read_pipe2?2048u:0u;       /* bit11 positive-enable: two outstanding bg reads */
 flags|=write_pipe2?4096u:0u;      /* bit12 positive-enable: two outstanding writes */
 if(queue_present&&ring_present&&ring_on){
  ring_emit_blit(op,src,dst,w,h,ss,ds,color,key,flags);   /* DDR descriptor ring */
  return;
 }
 if(!queue_present) B(8)=2;
 config(0x0c,op);config(0x10,src);config(0x14,dst);config(0x18,w);config(0x1c,h);
 config(0x20,ss);config(0x24,ds);config(0x28,color);config(0x40,key);config(0x44,flags);
 barrier();
 if(queue_present) {
  uint32_t qs;
  while(((qs=B(0x58))&31u)==16u){ if(qs&0x200u) fail(0x200u|B(0x68)); }
  if(qs&0x200u) fail(0x200u|B(0x68));
  B(0x5c)=1;
  blit_cmds++; queue_submitted++;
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
uint32_t triple_buffer;
/* Counts returns that handed back a buffer the video module is scanning. Must
   stay 0; it is the objective check for the deferred-confirmation path. */
uint32_t frame_pipe_bad_target;
/* Counts submits that ran with a flip still outstanding and no
   frame_pipeline_begin() in between, i.e. the caller rendered into the returned
   buffer before the previous latch was confirmed. Must stay 0. badtgt does NOT
   catch this case: the returned buffer is the old front, which is only unsafe
   because the flip that frees it has not latched yet. */
uint32_t frame_pipe_unconfirmed;
static uint32_t frame_pipe_confirmed;
/* 1 (default): confirm the previous flip at frame start instead of at submit,
   so the vblank latch hides behind the next frame's logic phase. 0 restores the
   original "wait at submit" order for a same-boot A/B ('z' key). */
uint32_t frame_defer_flip=1u;
static uint32_t present_target,present_active;
static uint32_t frame_pipe_pending_fb,frame_pipe_pending_ticket;
static uint32_t frame_pipe_pending;
void present_wait(void){
 uint32_t t=tick();uart_service();uint32_t rearmed=0;
 while(V(4)&2){
  uart_service();
  if(tick()-t>100000000u){
   /* A flip can lose its vblank window if the CPU was stopped in between (a
      JTAG frame dump halts the core for seconds) or if a request lands exactly
      on a boundary. Re-issue it once instead of killing the machine: the game
      center must survive a diagnostic capture, and a genuinely stuck flip still
      fails on the second timeout. */
   if(rearmed++)fail(4);
   if(present_active){V(8)=present_target;barrier();V(0x0c)=1;barrier();}
   t=tick();
  }
 }
 if(present_active&&V(0x10)!=present_target)fail(5);
 present_active=0;
}
/* At most one completed frame is queued. With three DDR buffers the returned
   buffer is owned solely by the renderer, even if this flip occurs immediately.
   Older bitstreams keep the blocking, two-buffer protocol. */
__attribute__((section(".text.ddr")))
static uint32_t present_issue(uint32_t fb) {
 present_wait();
 uint32_t front=V(0x10),next=FB0;
 if(triple_buffer){
  const uint32_t buffers[3]={FB0,FB1,FB2};next=0;
  for(unsigned i=0;i<3;i++)if(buffers[i]!=front&&buffers[i]!=fb)next=buffers[i];
  if(!next||front==fb)fail(0x501);
 }
 present_target=fb;present_active=1;
 V(8)=fb; barrier(); V(0x0c)=1;
 if(!triple_buffer){present_wait();next=fb==FB0?FB1:FB0;}
 return next;
}
__attribute__((section(".text.ddr")))
uint32_t present(uint32_t fb) {
 blit_fence();
 return present_issue(fb);
}

void frame_pipeline_reset(void){
 frame_pipe_pending=0; frame_pipe_pending_fb=0; frame_pipe_pending_ticket=0;
}
/* Confirm the flip issued at the previous submit.
 *
 * The main loop runs its logic steps (in heavy rRootage scenes foe_move_all
 * alone is 20-27 ms) BEFORE rr_frame_begin, so by the time we get here the
 * vblank latch of the previous flip has long completed and this returns
 * immediately. Waiting at the end of the submit instead would expose the full
 * 0..16.7 ms latch latency on the CPU's critical path -- measured as the
 * "drain" bucket (6.6-16.5 ms/frame, median ~14 ms at ~1000 bullets).
 *
 * The returned buffer is only rendered into after this call, so confirming the
 * latch here is what makes the old front safe to reuse. */
__attribute__((section(".text.ddr")))
void frame_pipeline_begin(void){
 if(!triple_buffer || !queue_present) return;
 if(frame_defer_flip){ present_wait(); frame_pipe_confirmed=1u; }
}
void frame_pipeline_stats_reset(void){
 frame_sched_publish_ticks=0; frame_sched_wait_ticks=0;
 frame_sched_frames=0; frame_sched_stalls=0;
}
/* Submit one rendered buffer and return a buffer that is safe for the next
   recording pass. With triple buffering, the previous pending frame is waited
   and latched only after the CPU has finished recording the current frame.
   Thus the GPU can execute frame N while the CPU records frame N+1. The
   one-frame pending limit bounds input latency and keeps scanout ownership
   explicit. Unsupported/dual-buffer bitstreams fall back to present(). */
__attribute__((section(".text.ddr")))
uint32_t frame_pipeline_submit(uint32_t rendered_fb){
 if(!triple_buffer || !queue_present){
  frame_pipeline_reset();
  return present(rendered_fb);
 }
 uint32_t ticket=blit_frame_submit();
 if(!ticket){
  frame_pipeline_reset();
  return present(rendered_fb);
 }
 /* The buffer handed back must be one the video module is NOT scanning.
    With the deferred confirmation V(0x10) still reads the OLD front, so the
    known new front is the frame being flipped here. Reading the stale register
    instead picks the buffer that is about to be displayed, and the CPU then
    draws into the visible image -- that showed up as intermittent black
    flashes. flipped==0 only on the very first submit after a reset, where no
    flip has been issued yet and V(0x10) is current. */
 uint32_t flipped=0;
 if(frame_pipe_pending){
  if(frame_defer_flip && !frame_pipe_confirmed) frame_pipe_unconfirmed++;
  {   /* RRFG（2026-09-28）：等上一帧 ticket（引擎消费）的耗时——定责渲染段
         隐藏等待是否就是引擎吞吐墙。 */
      extern uint32_t g_bfw_ticks, g_bfw_n;
      uint32_t t0=tick();
      blit_frame_wait(frame_pipe_pending_ticket);
      g_bfw_ticks += tick()-t0; g_bfw_n++;
  }
  flipped=frame_pipe_pending_fb;
  (void)present_issue(frame_pipe_pending_fb);
  /* With frame_defer_flip the latch is confirmed in frame_pipeline_begin(),
     after the next frame's logic phase has covered the vblank latency. The
     buffer this returns is the old front, which is only rendered into after
     that confirmation. */
  if(!frame_defer_flip) present_wait();
 }
 frame_pipe_pending=1;
 frame_pipe_pending_fb=rendered_fb;
 frame_pipe_pending_ticket=ticket;
 uint32_t front=(frame_defer_flip && flipped)?flipped:V(0x10);
 uint32_t next=0;
 const uint32_t buffers[3]={FB0,FB1,FB2};
 for(unsigned i=0;i<3;i++)
  if(buffers[i]!=front && buffers[i]!=rendered_fb){next=buffers[i];break;}
 if(!next)fail(0x502);
 if(next==front)frame_pipe_bad_target++;
 frame_pipe_confirmed=0u;   /* the next frame must call frame_pipeline_begin() again */
 return next;
}
void frame_pipeline_finish(void){
 if(!frame_pipe_pending)return;
 blit_frame_wait(frame_pipe_pending_ticket);
 (void)present_issue(frame_pipe_pending_fb);
 present_wait();
 frame_pipeline_reset();
}

void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 if(tile_recording&&tile_record_affine(src,fb,a,tint,add))return;
 uint32_t stride=fb==TILE_BASE?TILE_STRIDE:STRIDE;
 if(queue_present&&ring_present&&ring_on){
  ring_emit_affine(src,fb,a,tint,add);   /* single self-contained affine descriptor */
  return;
 }
 cfg(0x70,((uint32_t)a->th<<16)|a->tw);cfg(0x74,(uint32_t)a->u);cfg(0x78,(uint32_t)a->v);
 cfg(0x7c,(uint32_t)a->du);cfg(0x80,(uint32_t)a->dv);cfg(0x84,(uint32_t)a->ru);cfg(0x88,(uint32_t)a->rv);
 cfg(0x8c,tint);cfg(0x90,add);
 blit(4,src,fb+a->y*stride+a->x*4u,a->w,a->h,0,stride,0,0,(affine_uncached||affine_dirty)?256u:0u);affine_dirty=0;
}
/* 标量版 affine 提交：适配层已经把矩形和矩阵映射好了，不必再经过 Affine 结构
   体（那是一次"写内存再读回"）。rRootage 每条命令都要走这里，而在这颗核上
   每次访存约 11 个周期，省掉的往返直接变成帧率。 */
__attribute__((section(".text.ddr")))
void blit_affine_scalars(uint32_t src,uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,
                         int32_t u,int32_t v,int32_t du,int32_t dv,int32_t ru,int32_t rv,
                         uint32_t twth,uint32_t tint,uint32_t add){
 if(tile_recording){
  Affine a;
  a.x=(uint16_t)x;a.y=(uint16_t)y;a.w=(uint16_t)w;a.h=(uint16_t)h;
  a.u=u;a.v=v;a.du=du;a.dv=dv;a.ru=ru;a.rv=rv;
  a.tw=(uint16_t)(twth&0xffffu);a.th=(uint16_t)(twth>>16);
  if(tile_record_affine(src,fb,&a,tint,add))return;
 }
 {
  uint32_t stride=fb==TILE_BASE?TILE_STRIDE:STRIDE;
  if(queue_present&&ring_present&&ring_on){
   uint32_t flags=(affine_uncached||affine_dirty)?256u:0u;
   flags|=row_pipeline?0u:512u;
   flags|=background_pipeline?0u:1024u;
   flags|=read_pipe2?2048u:0u;
   flags|=write_pipe2?4096u:0u;
   flags|=dual_sample?8192u:0u;
   uint32_t* s=ring_slot();
   s[0]=4u;s[1]=src;s[2]=fb+y*stride+x*4u;s[3]=w;s[4]=h;
   s[5]=0u;s[6]=stride;s[7]=0u;s[8]=0u;s[9]=flags;s[10]=burst_cap;
   s[11]=twth;
   s[12]=(uint32_t)u;s[13]=(uint32_t)v;s[14]=(uint32_t)du;s[15]=(uint32_t)dv;
   s[16]=(uint32_t)ru;s[17]=(uint32_t)rv;s[18]=tint;s[19]=add;
   ring_commit(); blit_cmds++; affine_dirty=0;
   if(!queue_batch)blit_fence();
   return;
  }
  cfg(0x70,twth);cfg(0x74,(uint32_t)u);cfg(0x78,(uint32_t)v);
  cfg(0x7c,(uint32_t)du);cfg(0x80,(uint32_t)dv);cfg(0x84,(uint32_t)ru);cfg(0x88,(uint32_t)rv);
  cfg(0x8c,tint);cfg(0x90,add);
  blit(4,src,fb+y*stride+x*4u,w,h,0,stride,0,0,(affine_uncached||affine_dirty)?256u:0u);affine_dirty=0;
 }
}
/* Runtime A/B switch for the DDR command ring. Drains the active path and
   re-bases the producer/consumer indices so the two submit paths never mix. */
__attribute__((section(".text.ddr")))
void ring_toggle(void){
 if(!ring_present)return;
 if(ring_on){ ring_flush_all(); queue_submitted=B(0x64); ring_on=0; }
 else{
  ring_on=0; blit_fence();          /* drain any APB-path commands */
  /* Realign absolute counters with the continuous fetcher (tail/got are
     monotonic and cannot be reset without an FPGA reset). After flush_all every
     fetched command has completed, so f_got ring commands are in 0x64; base the
     completion window so in-flight is zero at the aligned slot phase. */
  uint32_t g=B(0xb8);
  r_submitted=r_cleaned=g; r_reclaimed=g; r_base=B(0x64)-g;
  B(0xb0)=(uint32_t)(uintptr_t)&ring_buf[0][0];
  B(0xb4)=g; barrier();             /* tail == got: fetcher idle and aligned */
  ring_on=1;
 }
 report("ring=",ring_on);
}
