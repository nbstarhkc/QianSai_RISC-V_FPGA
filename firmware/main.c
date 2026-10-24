/* "BLOB SURVIVORS" - a Vampire-Survivors style game for the RISC-V + FPGA
   BitBlt engine (competition problem 2). Boot, sprite-ROM build and the main
   loop live here; simulation is in game.c, drawing in render.c, and the
   engine/UART services in hw.c.

   The CPU only runs the game logic and posts commands; every visible pixel is moved
   by the engine. Pressing 's' switches to a pure-software renderer for a live FPS
   compare, and 'P' (host tool) dumps the presented frame over UART for inspection. */
#include "game.h"
#include "tile.h"
#include "sprites.h"
#include "realtime.h"
#include "kit/demo.h"
#include "usb_gamepad.h"
#include "gc_common.h"
#define SPR 32
#define TILE_ENEMY_A TILES
#define MAX_LOGIC_STEPS 8u

/* Work excludes presentation wait. Keep this separate from engine busy time:
   command preparation overlaps DMA; neither alone measures frame throughput. */
uint32_t work_peak,trail_ticks;
extern uint32_t diag_enemy_marker_us,diag_enemy_render_us,diag_enemy_visible_sum,diag_frames;
extern uint32_t kit_probe_cycles[8];
extern uint32_t kit_hit_calls,kit_hit_cells,kit_hit_checks;
extern uint32_t vector_accel;
extern unsigned kit_siege_kills,kit_siege_spawns,kit_siege_refill_off;

/* stock 链接的 sp_flush 弱兜底（无喂入器=空操作；SOA 强定义覆盖） */
void sp_flush(void) __attribute__((weak));
__attribute__((weak)) void sp_flush(void) {}
/* Boot + engine self-test + asset upload. Returns the first back buffer the
   caller may draw into. Shared by every screen of the game center. */
static uint32_t boot_init(void) {
 U(8)=54; U(0x0c)=7;   /* 100 MHz / 8 / 54 = 231481 baud (~230400, +0.5%) */
 /* The high-DDR game-center scratch is NOLOAD and the bootloader only zeroes
    .bss/.ddr_bss, so it starts as whatever DDR held. This covers both halves:
    .gcram_bss (the ported games' zero-initialised statics, e.g. the quantum-burst
    heap head, which must not look like a valid block list on the first malloc)
    and .gcram (hub selection, game state, star fields, stage ring index plane).
    Clearing them here is what makes the first hub frame deterministic. */
 { extern uint32_t __gcram_bss_start[],__gcram_end[];
   for(uint32_t *p=__gcram_bss_start;p<__gcram_end;p++)*p=0;
 }
 M(0)=0x12340001u;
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
 vid_fast=1;   /* .ddr_bss is NOLOAD (cleared, never initialised), so enable explicitly */
 sort_kc=1;
 identity_fast=1;
 kit_upload();
 text_gpu_init();
 reset_game();

 triple_buffer=V(0x24)==0x42554633u;report("triple_buffer=",triple_buffer);
 fill_rect(FB0,0,0,W,H,BGCOL); fill_rect(FB1,0,0,W,H,BGCOL);
 puts_("GAME CENTER: A/D select, F launch, Q back\r\n");
 report("elements=",(uint32_t)(MAX_ENEMY+MAX_BULLET+MAX_XP+1u));
 /* Autonomous USB gamepad host: report whether the receiver interface answers
    so a missing/old FPGA or an unplugged receiver is visible in the boot log. */
 report("usb_pad=",usb_gamepad_present()?1u:0u);
 return V(0x10)==FB0?FB1:FB0;
}

/* The Kit game, launched from the game center. Returns to the launcher when the
   player presses Q (or ESC) while the Kit's own main menu is on screen, which is
   the only screen where those keys were previously inert. */
void gc_run_kit(uint32_t *fbin) {
 uint32_t back=*fbin, hw_fps=0, sw_fps=0, frames=0, phase=0, last=tick();
 Realtime realtime;
 uint32_t logic_last=tick();
 realtime_reset(&realtime,FRAME_CYCLES,MAX_LOGIC_STEPS);
 sw_mode=0u;
 uint32_t drops=0, scan_prev=V(0x14), scan_phase=scan_prev;
 uint32_t frame_work=0, frame_missed=0, frame_eng=0, frame_cmds=0;
 uint32_t storm_t0=tick(), storm_n=0, storm_prev_mode=0, storm_prev_sw=0;
 work_peak=0;
 const unsigned perf_available=REG(IO_APB_SLAVE_0_INPUT+0x200u)==0x50455231u;
 if(perf_available)REG(IO_APB_SLAVE_0_INPUT+0x204u)=1;
 uint32_t sim_ticks=0,world_ticks=0,hud_ticks=0,flush_ticks=0,wait_ticks=0;
 uint32_t logic_ticks=0,logic_clamps=0;
 kit_return_hub=0;
 kit_demo_mode=0;
 {extern uint32_t g_sp_kit;g_sp_kit=0;sp_flush();}
 god_mode=auto_dodge_on=0;
 reset_game_input();
 kit_upload(); /* rRootage and the launcher reuse the Kit atlas DDR window. */
 reset_game();
 gc_uart_report("play","kit");
 for(;;) {
  uint32_t work_start=tick();
  uint32_t cmd0=blit_cmds;
  uint8_t scene_before_input=kg.scene;
  uint32_t frame_before_input=kg.frame;
  handle_input();
  if(gc_hold_request){gc_hold_request=0;gc_hold_for_capture(back);logic_last=tick();realtime.remainder=0;}
  if(kit_return_hub){ *fbin=back; gc_uart_report("exit","kit"); return; }
  uint32_t logic_now=tick();
  uint32_t elapsed=logic_now-logic_last;
  if(logic_rebase||kg.scene!=scene_before_input||kg.frame!=frame_before_input){
   /* Consume exactly one initial tick on start/resume/restart. Menu time
      must never enter the newly running simulation. */
   realtime_reset(&realtime,FRAME_CYCLES,MAX_LOGIC_STEPS);elapsed=0;logic_rebase=0;
  }
  uint8_t logic_steps=realtime_add(&realtime,elapsed);
  logic_clamps+=realtime.clamped_frames;realtime.clamped_frames=0;
  logic_last=logic_now;
  /* Autopilot is OFF by default so the operator drives; 'O' turns it back on for an
     unattended booth, where it is the only thing keeping the player alive. */
  if(auto_dodge_on && !game_over && !menu_open) auto_dodge();
  for(uint8_t step=0;step<logic_steps;step++) {
   uint8_t scene=kg.scene;
   step_game();
   logic_ticks++;
   if(kg.scene!=scene){realtime.remainder=0;break;}
  }
  uint32_t stage=tick();sim_ticks+=stage-work_start;
  if(sw_mode) draw_world(back,1); else draw_world(back,0);
  uint32_t end=tick();world_ticks+=end-stage;stage=end;
  draw_hud(back,hw_fps,sw_fps,sw_mode,live_count());
  end=tick();hud_ticks+=end-stage;stage=end;
  { /* Engine-busy cycles for THIS frame, for the cost report. */
   uint32_t used=eng_cycles-eng_mark; eng_mark=eng_cycles;
   frame_eng=used;
   load_avg=(load_avg*3u+used)/4u;
  }
  sync_cache();
  barrier();
  end=tick();flush_ticks+=end-stage;
  /* Measure all frame work through the cache flush, before any VBlank wait.
     This telemetry does not reduce waves or the active enemy population. */
  { uint32_t work=tick()-work_start;
   frame_work=work;
   if(work>work_peak) work_peak=work; else work_peak=(work_peak*7u+work)/8u;
  }
  stage=tick();back=present(back);wait_ticks+=tick()-stage;
  /* Count all missed VBlanks, including telemetry overhead. No excluded frame. */
  frame_missed=0;
  { uint32_t sc=V(0x14), d=sc-scan_prev; scan_prev=sc;
    if(d>1u && d<1000u){frame_missed=d-1u;drops+=frame_missed;} }
  frame_cmds=blit_cmds-cmd0;
  if(kit_demo_mode==7)kit_storm_tick(frame_work,frame_missed,frame_eng,frame_cmds,sw_mode);
  kit_trial_tick(frame_work,frame_missed,frame_eng,sw_mode);
  kit_showcase_tick(frame_work,frame_missed,frame_eng);
  /* A 60-frame telemetry window is too long for the software storm (it can be
     below 2 FPS).  Give the HUD a shorter, still-smoothed estimate while the
     stress scene is live; the normal 60-frame report remains unchanged. */
  if(kit_demo_mode==7){
   if(storm_prev_mode!=7||sw_mode!=storm_prev_sw){storm_t0=tick();storm_n=0;}
   if(++storm_n>=10u){
    uint32_t now=tick(),cpf=(now-storm_t0)/storm_n;
    uint32_t f=cpf?100000000u/cpf:999u;
    if(f>999u)f=999u;
    if(f){if(sw_mode)sw_fps=f;else hw_fps=f;}
    storm_t0=now;storm_n=0;
   }
  }else{storm_n=0;storm_t0=tick();}
  storm_prev_mode=kit_demo_mode;
  storm_prev_sw=sw_mode;
  frames++; phase++;
  if(grab_req) {
   grab_req=0;
   present_wait(); /* audit/capture must match the most recently drawn state */
   /* read true DDR: a fence alone does NOT clean the D-cache, so the flush is
      what actually makes these reads see the engine's writes. */
   sync_cache(); barrier();
   send_frame();
   /* A diagnostic capture deliberately freezes the simulation. */
   logic_last=tick();realtime.remainder=0;
  }

  if(phase>=PHASE_FRAMES && !kit_trial_active && kit_demo_mode!=8 && telemetry_begin()) {
   if(perf_available)REG(IO_APB_SLAVE_0_INPUT+0x204u)=0;
   uint32_t now=tick();
   uint32_t cpf=(now-last)/PHASE_FRAMES;
   uint32_t fps=cpf?100000000u/cpf:999u;
   if(fps>999u) fps=999u;
   if(sw_mode) sw_fps=fps; else hw_fps=fps;
   if(!(kit_demo_mode==7)){
    if(sw_mode) { puts_("SW fps="); hex(fps); puts_("\r\n"); }
    else { puts_("HW fps="); hex(fps); puts_("\r\n");
           report(" eng=",eng_cycles/PHASE_FRAMES); }
   report(" cpf=",cpf);
   report(" sim_ticks=",sim_ticks/phase);report(" world_ticks=",world_ticks/phase);
   report(" logic_ticks=",logic_ticks);report(" logic_clamps=",logic_clamps);
   for(unsigned i=0;i<8;i++){puts_(" c");putc_((char)('0'+i));putc_('=');hex(kit_cpu_cycles[i]/phase);puts_("\r\n");kit_cpu_cycles[i]=0;}
   report(" pvec=",kit_probe_cycles[4]/phase);report(" etot=",kit_probe_cycles[5]/phase);
   report(" pvis=",kit_probe_cycles[6]/phase);report(" phit=",kit_probe_cycles[7]/phase);
   report(" pcoll=",kit_probe_cycles[0]/phase);report(" pdmg=",kit_probe_cycles[1]/phase);
   report(" pcopy=",kit_probe_cycles[2]/phase);report(" pprop=",kit_probe_cycles[3]/phase);
   report(" hitcalls=",kit_hit_calls/phase);report(" hitcells=",kit_hit_cells/phase);report(" hitchecks=",kit_hit_checks/phase);
   for(unsigned i=0;i<8;i++)kit_probe_cycles[i]=0;
   kit_hit_calls=kit_hit_cells=kit_hit_checks=0;
   report(" hud_ticks=",hud_ticks/phase);report(" flush_ticks=",flush_ticks/phase);
   report(" wait_ticks=",wait_ticks/phase);report(" trail_ticks=",trail_ticks/phase);
   report(" ncmd=",blit_cmds/phase);
   report(" glyph=",hud_glyphs/phase);
   report(" wterr=",cpu_terrain/phase);report(" wsort=",cpu_sort/phase);report(" scull=",sort_cull/phase);report(" sp0=",sort_p0/phase);report(" sp1=",sort_p1/phase);report(" ce=",cull_e/phase);report(" cd=",cull_d/phase);
   report(" wshad=",cpu_shadow/phase);report(" wbody=",cpu_body/phase);
   report(" diag_enemy_marker=",diag_enemy_marker_us/phase);report(" diag_enemy_render=",diag_enemy_render_us/phase);report(" diag_nen_visible=",diag_frames?diag_enemy_visible_sum/diag_frames:0);
   report(" siege_kills=",kit_siege_kills/phase);report(" siege_spawns=",kit_siege_spawns/phase);report(" siege_refill_off=",kit_siege_refill_off);
   report(" wproj=",cpu_projfx/phase);report(" wfence=",cpu_fence/phase);
   report(" wmake=",make_ticks/phase);report(" wsub=",submit_ticks/phase);
   for(unsigned i=0;i<7;i++){puts_(" se");putc_((char)('0'+(int)i));putc_('=');hex(stage_eng[i]/phase);puts_("\r\n");stage_eng[i]=0;}
   report(" idf=",identity_fast);
   report(" vid=",vid_fast);
   report(" skc=",sort_kc);
   report(" prof=",prof_cmd);
   report(" chit=",B(0x94));report(" cmiss=",B(0x98));
  {extern void rr_perf_report1(const char*)__attribute__((weak));extern void rr_perf_report2(const char*)__attribute__((weak));if(rr_perf_report1)rr_perf_report1("shad");if(rr_perf_report2)rr_perf_report2("body");}
   report(" alive=",live_count());
   /* Once per phase: prove the O(1) cached count equals the original full scan
      (same ±48/±32/±24 margins). Costs one scan per 60 frames, not per frame. */
   report(" lvchk=",(kit_live_count_scan()==kit_live_count())?1u:0u);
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
   /* Live gamepad readout: reports/errors plus the raw 0x80 snapshot, so a
      stick that the FPGA never sees is visible in the log next to the state. */
   if(usb_gamepad_present()){
    report(" pad=",gc_gamepad_reports());report(" pad_err=",gc_gamepad_errors());
    report(" pad_st=",usb_gamepad_state());
    report(" pad_bt=",usb_gamepad_read(USB_GAMEPAD_BUTTONS));
    report(" pad_l=",usb_gamepad_read(USB_GAMEPAD_LEFT_AXIS));
    report(" pad_v=",usb_gamepad_read(USB_GAMEPAD_STATE));
    /* RX:RY raw. On a Flydigi pad this is the motion channel, so a configured
       motion map is visible here as the pair moving while the pad is tilted. */
    report(" pad_r=",usb_gamepad_read(USB_GAMEPAD_RIGHT_AXIS));
   }
   report(" enemy_tier=",kg.enemy_tier+1);report(" endless=",kg.frame>=kg.endless_start);
   report(" endless_pending=",kg.endless_pending);report(" chests=",kg.chests_spawned);
   report(" supplies=",kg.supplies_spawned);report(" props=",kg.props_spawned);
   { unsigned started=0,pending=0;
     for(unsigned i=0;i<KIT_WAVES;i++){started+=kg.wave_started[i]!=0;pending+=kg.wave_pending[i];}
     report(" waves=",started);report(" pending=",pending);
   }
   report(" cap=",burst_cap);
   report(" affine_uncached=",affine_uncached);
   report(" triple_buffer=",triple_buffer);report(" gpu_text=",gpu_text);report(" row_pipe=",row_pipeline);report(" bolt_slice=",lightning_slices);
   report(" gem_cache=",gem_cache);
   report(" bg_pipe=",background_pipeline);
   report(" rdp2=",read_pipe2);
   report(" noMidFence=",no_midfence);
   report(" wrp2=",write_pipe2);
   report(" vec=",vector_accel);
   /* Host tools drive unattended captures: report the two playback switches so
      a script can set them instead of blind-toggling them. */
   report(" god=",god_mode);report(" autopilot=",auto_dodge_on);
   report(" tile=",tile_present&&tile_enabled);report(" tile_cmds=",tile_commands);
   report(" tile_refs=",tile_references);report(" tile_fallbacks=",tile_fallbacks);
   report(" tile_build=",tile_build_ticks);report(" tile_play=",tile_play_ticks);
   if(affine_present){report(" tex_hits=",B(0x94));report(" tex_misses=",B(0x98));}
   report(" underflow=",V(0x18)); report(" axi_errors=",V(0x1c));
   report(" scan_banks=",V(0x2c));report(" scan_max=",V(0x28));
   /* Exact timing: sc_delta is how many scanout vsyncs this phase's 60 iterations
      really spanned, so the true frame rate is 60/(sc_delta/60) = 3600/sc_delta - not
      a rounded average. fdrop counts iterations that spanned more than one vsync. */
   { uint32_t sc=V(0x14); report(" sc_delta=",sc-scan_phase); scan_phase=sc; }
   report(" fdrop=",drops);
   report(" px=",(uint32_t)player_x); report(" py=",(uint32_t)player_y);
   report(" rx=",rx_count);
   if(perf_available){
    report(" perf_ticks=",REG(IO_APB_SLAVE_0_INPUT+0x208u));
    for(unsigned i=0;i<32;i++){
     puts_(" p");putc_("0123456789abcdef"[i>>4]);putc_("0123456789abcdef"[i&15]);putc_('=');
     hex(REG(IO_APB_SLAVE_0_INPUT+0x210u+i*4u));puts_("\r\n");
    }
   }
   /* Legacy residual includes presentation wait; use the stage timings above
      to diagnose CPU costs. It is not a CPU utilization measurement. */
   report(" cpu=",(cpf>load_avg)?(cpf-load_avg):0u);
   }
   last=now; phase=0; eng_cycles=0; eng_mark=0;   /* both, or the delta wraps */
   drops=0; telemetry_end();
   sim_ticks=world_ticks=hud_ticks=flush_ticks=wait_ticks=trail_ticks=0;
   logic_ticks=logic_clamps=0;
   cost_bg=0; cost_enemy=0; cost_copy=0; calls_bg=0; calls_enemy=0; calls_copy=0;
   blit_cmds=0;
   hud_glyphs=0;
   cpu_terrain=cpu_sort=cpu_shadow=cpu_body=cpu_projfx=cpu_fence=0;
   sort_cull=sort_p0=sort_p1=cull_e=cull_d=0;
   make_ticks=submit_ticks=0;
   diag_enemy_marker_us=diag_enemy_render_us=diag_enemy_visible_sum=diag_frames=0;
   for(unsigned i=0;i<8;i++)kit_probe_cycles[i]=0;
   kit_hit_calls=kit_hit_cells=kit_hit_checks=0;
   kit_siege_kills=kit_siege_spawns=0;
   if(perf_available)REG(IO_APB_SLAVE_0_INPUT+0x204u)=1;
  }
  M(0)=0x600dc0deu; M(4)=frames; M(8)=hw_fps; M(12)=sw_fps;
  M(16)=score; M(20)=health; M(24)=V(0x18); M(28)=V(0x1c);
 }
}

/* Boot game center: the launcher is the first screen, every game is a nested
   loop that returns here, and the RT L is never re-initialised between games. */
void main(void) {
 uint32_t back=boot_init();
 for(;;) {
  int sel=gc_run_hub(&back);
  (void)sel;
#ifndef DEMO_ONLY
  if(sel==1)      gc_run_shmup(&back);
  else if(sel==2) gc_run_qb(&back);
  else if(sel==3) gc_run_ecs(&back);
  else if(sel==4) gc_run_rrootage(&back);
  else
#endif
  gc_run_kit(&back);
 }
}
