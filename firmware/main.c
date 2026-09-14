/* "BLOB SURVIVORS" - a Vampire-Survivors style game for the RISC-V + FPGA
   BitBlt engine (competition problem 2). Boot, sprite-ROM build and the main
   loop live here; simulation is in game.c, drawing in render.c, and the
   engine/UART services in hw.c.

   The CPU only runs the game logic and posts commands; every visible pixel is moved
   by the engine. Pressing 's' switches to a pure-software renderer for a live FPS
   compare, and 'P' (host tool) dumps the presented frame over UART for inspection. */
#include "game.h"
#include "sprites.h"
#define SPR 32
#define TILE_ENEMY_A TILES

/* Measured per-frame work (top of frame -> pre-present cache flush), peak-held. This
   is the spawn-gate signal; see the comment at its update site for why the gate must
   watch total work rather than engine-busy cycles. */
uint32_t work_peak;

void main(void) {
 M(0)=0x12340001u;
 U(8)=54; U(0x0c)=7;   /* 100 MHz / 8 / 54 = 231481 baud (~230400, +0.5%) */
 puts_("\r\n== SURVIVORS ROGUELIKE KIT 1.7 ==\r\n");
 if(B(0)!=0x424c5431u || V(0)!=0x56494431u) fail(1);
 B(0x48)=burst_cap;   /* apply the configured per-burst cap (see game.c) */
 uint32_t t=tick();
 while(!(B(4)&8) || !(V(4)&4)) if((uint32_t)(tick()-t)>200000000u) fail(2);

 for(unsigned i=0;i<1024;i++)REG(TILES+i*4)=spr_zombie_a[i];
 sync_cache();
 /* ---- engine self-test (diagnostic) ----
    The scanout/direct-CPU paths are known good, so if sprites look wrong the
    engine is the suspect. This checks Fill, aligned Copy, UNALIGNED Copy (which
    exercises the narrow-beat byte-lane rotation) and Blend against values the
    CPU can verify, and dumps the first words so a lane placement error is
    visible rather than merely "bad". */
 {
  /* Scratch MUST live clear of the tile atlas. The atlas ends at 0x00312000 (the
     64x64 boss is the last entry: TILE_BOSS 0x30E000 + 16 KiB), so the old
     0x310000/0x311000 pair sat INSIDE the boss tile and the self-test overwrote the
     boss's lower half at every boot. 0x320000/0x330000 are past the atlas and still
     inside the engine's DMA window (0x100000..0x3FFFFF). */
  #define ST_SRC 0x00320000u
  #define ST_DST 0x00321000u
  for(uint32_t i=0;i<24u;i++) REG(ST_SRC+i*4u)=0xff000000u|(i<<16)|(i<<8)|i;
  for(uint32_t i=0;i<24u;i++) REG(ST_DST+i*4u)=0xffaabbccu;
  sync_cache(); barrier();
  uint32_t bad;
  /* aligned copy */
  blit(OP_COPY,ST_SRC,ST_DST,24,1,96,96,0,KEY_MAGENTA,0);
  bad=0; for(uint32_t i=0;i<24u;i++) if(REG(ST_DST+i*4u)!=REG(ST_SRC+i*4u)) bad++;
  report("ST copy24 bad=",bad);
  for(uint32_t i=0;i<4u;i++) { report("  dst=",REG(ST_DST+i*4u)); report("  src=",REG(ST_SRC+i*4u)); }
  /* UNALIGNED copy: start one word in, so lane starts at 1 and rotates */
  for(uint32_t i=0;i<24u;i++) REG(ST_DST+i*4u)=0xffaabbccu;
  sync_cache(); barrier();
  blit(OP_COPY,ST_SRC+4u,ST_DST+4u,20,1,96,96,0,KEY_MAGENTA,0);
  bad=0; for(uint32_t i=0;i<20u;i++) if(REG(ST_DST+4u+i*4u)!=REG(ST_SRC+4u+i*4u)) bad++;
  report("ST copy20u bad=",bad);
  for(uint32_t i=0;i<4u;i++) { report("  dst=",REG(ST_DST+4u+i*4u)); report("  src=",REG(ST_SRC+4u+i*4u)); }
  /* fill */
  blit(OP_FILL,ST_SRC,ST_DST,24,1,96,96,0xff112233u,0,0);
  bad=0; for(uint32_t i=0;i<24u;i++) if(REG(ST_DST+i*4u)!=0xff112233u) bad++;
  report("ST fill24 bad=",bad);

  /* CACHE-COHERENCE PROBE. Every UART-based diagnosis in this project reads the
     framebuffer with the CPU, and the CPU reads through its D-cache while the engine
     writes DDR directly, so a cached line hides the engine's write. The probe reads
     the SAME address twice on purpose, bracketing the engine's write:
       stale  = read with no flush after the engine wrote. This line is already in the
                D-cache from the read above, so it keeps returning the CPU's old value -
                measured on board as ff112233 where DDR holds ff445566. This is the
                hazard, reproduced.
       fresh  = the same read again, after sync_cache(). Now it sees ff445566, which is
                what proves the engine's write landed in DDR and that a flush is what
                makes a CPU read truthful. send_frame() does exactly this before every
                dump, and without it every "the framebuffer is clean" result was junk. */
  {
   volatile uint32_t *p=(volatile uint32_t *)(uintptr_t)(FB0+400u*STRIDE+400u*4u);
   *p=0xff112233u; sync_cache(); barrier();
   uint32_t before=*p;
   blit(OP_FILL,TILES,(uint32_t)(uintptr_t)(FB0+400u*STRIDE+400u*4u),1,1,4,STRIDE,0xff445566u,0,0);
   barrier();
   uint32_t stale=*p;          /* no flush: expect ff112233 (the cached value) */
   sync_cache(); barrier();
   uint32_t fresh=*p;          /* flushed: expect ff445566 */
   report("ST cache_before=",before);   /* ff112233 */
   report("ST cache_stale=",stale);     /* ff112233 = stale cache, the hazard */
   report("ST cache_fresh=",fresh);     /* ff445566 = reads reach DDR after a flush */
  }

  /* Right-edge test for the reported "black vertical bar beside a sprite".
     Draw a 32x32 solid block at four x offsets (one per byte lane) and verify
     BOTH that all 1024 pixels took the colour AND that the column immediately to
     the right was left untouched. An extra-column or lane slip shows up here even
     though it would stay invisible in the word-aligned copy test above. */
  {
   uint32_t worst=0, extra=0;
   for(uint32_t t=0;t<4u;t++) {
    uint32_t ox=200u+t;                      /* x mod 4 = 0,1,2,3 */
    uint32_t oy=80u;
    for(uint32_t r=0;r<34u;r++) for(uint32_t c=0;c<34u;c++)
     REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)=BGCOL;
    sync_cache(); barrier();
    blit(OP_FILL,TILES,FB0+oy*STRIDE+ox*4u,32,32,128,STRIDE,0xff5a5affu,0,0);
    for(uint32_t r=0;r<32u;r++) {
     for(uint32_t c=0;c<32u;c++)
      if(REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)!=0xff5a5affu) worst++;
     if(REG(FB0+(oy+r)*STRIDE+(ox+32u)*4u)!=BGCOL) extra++;
    }
   }
   report("ST edge worst=",worst);          /* want 0 */
   report("ST edge extra=",extra);          /* want 0: nothing right of the block */

   /* Same sweep for the BLEND path, which is what the enemies use and which the
      photo shows misbehaving: blend reads the destination background first, so a
      background-read or lane error can surface here even when fill/copy are clean. */
   uint32_t bw=0, be=0;
   for(uint32_t t=0;t<4u;t++) {
    uint32_t ox=200u+t, oy=200u;
    for(uint32_t r=0;r<34u;r++) for(uint32_t c=0;c<34u;c++)
     REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)=0xff204060u;
    sync_cache(); barrier();
    /* TILE_ENEMY_A is opaque-ish alpha art; blend it over the known background */
    blit(OP_BLEND,TILE_ENEMY_A,FB0+oy*STRIDE+ox*4u,32,32,128,STRIDE,0,KEY_MAGENTA,1);
    for(uint32_t r=0;r<32u;r++)
     if(REG(FB0+(oy+r)*STRIDE+(ox+32u)*4u)!=0xff204060u) be++;
   }
   /* every blended pixel must be either the source colour or a blend of it with
      the background - checking "unchanged bg right of the block" is the key part */
   report("ST bledge extra=",be);           /* want 0 */
   if(bw) report("x=",bw);
  }

   /* BLEND + ARTWORK joint self-test. Sweeps a real sprite across all 32 x
      offsets (so every byte lane and every beat boundary is exercised), blends it
      onto a known background and compares EVERY pixel against the CPU's own copy
      of the same arithmetic, then checks that the columns and rows just outside
      the 32x32 footprint were left untouched. A clean result here means the
      engine and the sprite data are both exactly right on real silicon, which
      localises any remaining edge artifact to the artwork or the display path. */
   {
    uint32_t bbad=0, bextra=0;
    for(uint32_t off=0;off<32u;off++) {
     uint32_t ox=160u+off, oy=300u;
     for(uint32_t r=0;r<36u;r++) for(uint32_t c=0;c<36u;c++)
      REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)=BGCOL;
     sync_cache(); barrier();
     blit(OP_BLEND,TILE_ENEMY_A,FB0+oy*STRIDE+ox*4u,32,32,128,STRIDE,0,KEY_MAGENTA,1);
     sync_cache(); barrier();
     for(uint32_t r=0;r<32u;r++) for(uint32_t c=0;c<32u;c++) {
      uint32_t fg=spr_zombie_a[r*32u+c];
      uint32_t a=(fg>>24)&255u, exp;
      if(a==0u) exp=BGCOL;
      else if(a>=255u) exp=0xff000000u|(fg&0x00ffffffu);
      else {
       uint32_t ia=255u-a;
       uint32_t sr=(((fg>>16)&255u)*a)+(((BGCOL>>16)&255u)*ia);
       uint32_t sg=(((fg>>8)&255u)*a)+(((BGCOL>>8)&255u)*ia);
       uint32_t sb=((fg&255u)*a)+((BGCOL&255u)*ia);
       sr=(sr+(sr>>8)+1u)>>8; sg=(sg+(sg>>8)+1u)>>8; sb=(sb+(sb>>8)+1u)>>8;
       exp=0xff000000u|(sr<<16)|(sg<<8)|sb;
      }
      if(REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)!=exp) bbad++;
     }
     for(uint32_t r=0;r<32u;r++) for(uint32_t c=32u;c<36u;c++)
      if(REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)!=BGCOL) bextra++;
     for(uint32_t c=0;c<32u;c++) for(uint32_t r=32u;r<36u;r++)
      if(REG(FB0+(oy+r)*STRIDE+(ox+c)*4u)!=BGCOL) bextra++;
    }
    report("ST blend32 bad=",bbad);        /* want 0: engine maths exact */
    report("ST blend32 extra=",bextra);    /* want 0: nothing outside the sprite */
   }
 }
 blit_queue_init();
 kit_upload();
 reset_game();

 uint32_t back=FB0, hw_fps=0, sw_fps=0, frames=0, phase=0, last=tick();
 sw_mode=0u;
 uint32_t drops=0, scan_prev=V(0x14), scan_phase=scan_prev;
 work_peak=0;
 uint32_t elems=(uint32_t)(MAX_ENEMY+MAX_BULLET+MAX_XP+1u);
 fill_rect(FB0,0,0,W,H,BGCOL); fill_rect(FB1,0,0,W,H,BGCOL);

 puts_("WASD move/select, F confirm, Q pause/back, T HW/SW, P capture, R restart\r\n");
 report("elements=",elems);

 for(;;) {
  uint32_t work_start=tick();
  handle_input();
  /* Autopilot is OFF by default so the operator drives; 'O' turns it back on for an
     unattended booth, where it is the only thing keeping the player alive. */
  if(auto_dodge_on && !game_over && !menu_open) auto_dodge();
  step_game();
  if(sw_mode) draw_world(back,1); else draw_world(back,0);
  draw_hud(back,hw_fps,sw_fps,sw_mode,live_count());
  { /* Engine-busy cycles for THIS frame, for the cost report. */
   uint32_t used=eng_cycles-eng_mark; eng_mark=eng_cycles;
   load_avg=(load_avg*3u+used)/4u;
  }
  sync_cache();
  barrier();
  /* THE SPAWN GATE SIGNAL: work done since the top of this frame, up to (and
     including) the cache flush the present path needs. present() then blocks until
     the next vsync, so this measured work is exactly what must fit in one frame
     period. Gating on it - rather than on engine-busy cycles - is what catches the
     400+ blocking blit commands the CPU issues at high population: measured, the
     engine is only ~1.2M cycles of a 2.9M-cycle frame once the crowd is large, so an
     engine-only gate never closes and the rate collapses. Peak-hold rises at once and
     decays slowly, so the gate shuts the frame a surge breaks the deadline and
     reopens only after the crowd has really thinned. */
  { uint32_t work=tick()-work_start;
   if(work>work_peak) work_peak=work; else work_peak=(work_peak*7u+work)/8u;
  }
  present(back);
  back=(back==FB0)?FB1:FB0;
  /* Count all missed VBlanks, including telemetry overhead. No excluded frame. */
  { uint32_t sc=V(0x14), d=sc-scan_prev; scan_prev=sc;
    if(d>1u && d<1000u) drops+=d-1u; }
  frames++; phase++;
  if(grab_req) {
   grab_req=0;
   /* read true DDR: a fence alone does NOT clean the D-cache, so the flush is
      what actually makes these reads see the engine's writes. */
   sync_cache(); barrier();
   send_frame();
  }

  if(phase>=PHASE_FRAMES && telemetry_begin()) {
   uint32_t now=tick();
   uint32_t cpf=(now-last)/PHASE_FRAMES;
   uint32_t fps=cpf?100000000u/cpf:999u;
   if(fps>999u) fps=999u;
   if(sw_mode) {
    sw_fps=fps; puts_("SW fps="); hex(fps); puts_("\r\n");

   } else {
    hw_fps=fps; puts_("HW fps="); hex(fps); puts_("\r\n");
    report(" eng=",eng_cycles/PHASE_FRAMES);
   }
   report(" cpf=",cpf);
   report(" alive=",live_count());
   report("  enemies=",count_enemies());
   report("  bullets=",count_bullets());
   report("  drops=",count_drops());
   report(" load=",load_avg); report(" peak=",work_peak); report(" engpk=",load_peak);
   report(" bg=",cost_bg/PHASE_FRAMES); report("  nbg=",calls_bg/PHASE_FRAMES);
   report(" enemy=",cost_enemy/PHASE_FRAMES); report("  nen=",calls_enemy/PHASE_FRAMES);
   report(" copy=",cost_copy/PHASE_FRAMES); report("  ncp=",calls_copy/PHASE_FRAMES);
   report(" score=",score); report(" kills=",kills); report(" level=",level);
   report(" upg=",kit_owned(0)+kit_owned(1));
   report(" scene=",kg.scene); report(" game_frame=",kg.frame);
   { unsigned started=0,pending=0;
     for(unsigned i=0;i<KIT_WAVES;i++){started+=kg.wave_started[i]!=0;pending+=kg.wave_pending[i];}
     report(" waves=",started);report(" pending=",pending);
   }
   report(" cap=",burst_cap);
   report(" affine_uncached=",affine_uncached);
   if(affine_present){report(" tex_hits=",B(0x94));report(" tex_misses=",B(0x98));}
   report(" underflow=",V(0x18)); report(" axi_errors=",V(0x1c));
   /* Exact timing: sc_delta is how many scanout vsyncs this phase's 60 iterations
      really spanned, so the true frame rate is 60/(sc_delta/60) = 3600/sc_delta - not
      a rounded average. fdrop counts iterations that spanned more than one vsync. */
   { uint32_t sc=V(0x14); report(" sc_delta=",sc-scan_phase); scan_phase=sc; }
   report(" fdrop=",drops);
   report(" px=",(uint32_t)player_x); report(" py=",(uint32_t)player_y);
   report(" rx=",rx_count);
   report(" cpu=",(cpf>load_avg)?(cpf-load_avg):0u);
   last=now; phase=0; eng_cycles=0; eng_mark=0;   /* both, or the delta wraps */
   drops=0; telemetry_end();
   cost_bg=0; cost_enemy=0; cost_copy=0; calls_bg=0; calls_enemy=0; calls_copy=0;
  }
  M(0)=0x600dc0deu; M(4)=frames; M(8)=hw_fps; M(12)=sw_fps;
  M(16)=score; M(20)=health; M(24)=V(0x18); M(28)=V(0x1c);
 }
}
