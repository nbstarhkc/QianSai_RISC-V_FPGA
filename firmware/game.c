/* Sapphire input adapter for the portable Kit simulation. */
#include "game.h"
#include "tile.h"
#include "kit/save.h"
#include "kit/demo.h"
#include "gc_common.h"
extern unsigned kit_siege_refill_off;
extern uint32_t vector_accel;
uint32_t score,level,kills,xp,xp_need,health,game_over,menu_open;
int32_t player_x,player_y,cam_x,cam_y;
uint32_t god_mode,sw_mode,auto_dodge_on,burst_cap=128,rx_count;
uint32_t load_avg,load_peak,eng_mark;
/* Set when the player asks the launcher for the screen back. .ddr_bss is NOLOAD,
   so gc_run_kit() writes 0 before every launch instead of trusting a static
   initialiser. Only the Kit main menu raises it; Q keeps its meaning everywhere
   else in the game. */
uint32_t kit_return_hub __attribute__((section(".ddr_bss")));
/* Raised by '%' in handle_input() and polled by gc_run_kit(); the hub and the
   ported games call gc_hold_for_capture() straight from gc_poll(). Defined here
   rather than in gc_common.c so the host input test can link game.c on its own. */
uint32_t gc_hold_request __attribute__((section(".gcram")));
/* Held direction mask = PC controller packets OR the live gamepad. They are
   kept apart because a packet only arrives every 100 ms: if the gamepad's bits
   were ORed straight into the packet latch they would never clear and the
   character would keep walking after the stick was released. */
static uint8_t mask,pad_mask,pending_pulse;
static uint8_t input_escape,input_pad __attribute__((section(".gcram")));
__attribute__((section(".text.ddr"))) void reset_game_input(void){
 mask=pad_mask=pending_pulse=input_escape=input_pad=0;
 gc_gamepad_reset();
 gc_hold_request=grab_req=0;logic_rebase=1;
 while((U(4)>>24)!=0u)(void)U(0);
}
uint32_t logic_rebase;
static void snapshot(void){
 score=kg.gold;level=kg.level;kills=kg.kills;xp=kg.xp;xp_need=kg.xp_need;health=(uint32_t)kg.hp;
 game_over=kg.scene==K_DEAD||kg.scene==K_WIN;menu_open=kg.scene!=K_RUN;
 player_x=kg.x/KQ;player_y=kg.y/KQ;cam_x=kg.cam_x;cam_y=kg.cam_y;
}
void reset_game(void){kit_init(0x17853921);kit_storm_reset();report("save_load=",(uint32_t)kit_save_load());report("save_gold=",ksave.gold);report("save_characters=",ksave.unlocked);snapshot();}
void step_game(void){kg.invincible=(uint8_t)god_mode;kg.autopilot=(uint8_t)auto_dodge_on;kit_set_keys(mask|pending_pulse);pending_pulse=0;if(kit_demo_mode)kit_demo_step();else kit_step();snapshot();}
void auto_dodge(void){} /* Applied once by kit_step(). */
uint32_t live_count(void){
 uint32_t n=kit_live_count();
 if(kit_demo_mode==7)n+=KIT_STORM_KEY_COUNT;
 return n;
}
uint32_t count_enemies(void){return kg.alive_enemies;}
uint32_t count_bullets(void){return kg.alive_shots;}
uint32_t count_drops(void){return kg.alive_drops;}
__attribute__((section(".text.ddr"),noinline))
static void controller_state(uint8_t next){
 uint8_t rising=next&~input_pad;input_pad=next;pad_mask=next&15u;input_escape=0;
 if(kg.scene!=K_RUN){if(rising&5u)kit_input('a');if(rising&10u)kit_input('d');}
 if(rising&16u)kit_input('f');
}
void handle_input(void){
 uint8_t pulse=0;
 while((U(4)>>24)!=0u){char ch=(char)(U(0)&255u);rx_count++;
  if(input_escape){
   controller_state((uint8_t)ch&63u);
   continue;
  }
  if(ch=='*'){input_escape=1;continue;}
  if(ch>='A'&&ch<='Z')ch=(char)(ch+'a'-'A');
  /* In its own main menu the Kit has no use for Q/ESC, so that is the one place
     they hand the display back to the game center. */
  if((ch=='q'||ch==27)&&kg.scene==K_MAIN){kit_return_hub=1;continue;}
  /* Full-screen sprite-storm demo.  '0' enters/leaves, '5' runs/stops the
     automatic 60 FPS limit search, and the existing 't'/X toggle switches the
     whole frame between CPU software and the FPGA engine. */
  if(ch=='0'){
   if(kit_demo_mode==7){kit_demo_mode=0;kit_storm_scan=0;kit_start(kg.character,kg.stage);}
   else kit_storm_begin(sw_mode);
   mask=pending_pulse=0;logic_rebase=1;continue;
  }
  if(ch=='5'){kit_storm_scan_toggle(sw_mode);continue;}
  if(kit_demo_mode==7){
   if(ch==':'){sw_mode=0;kit_storm_begin(0);mask=pending_pulse=0;logic_rebase=1;continue;}
   if(ch=='$'||ch=='&'){sw_mode=ch=='&';kit_storm_backend_changed(sw_mode);continue;}
   if(ch=='6'){kit_trial_game^=1;continue;}
   if(ch=='|'){kit_trial_frozen^=1;continue;}
   if(ch=='{'){kit_storm_set(kit_storm_n>4?kit_storm_n-4:4);continue;}
   if(ch=='}'){kit_storm_set(kit_storm_n+4);continue;}
   if(ch=='<'){kit_storm_set(kit_storm_n>1?kit_storm_n-1:1);continue;}
   if(ch=='>'){kit_storm_set(kit_storm_n+1);continue;}
   if(ch==','){kit_trial_start(60,sw_mode);continue;}
   if(ch=='='){kit_trial_start(120,sw_mode);continue;}
   if(ch=='+'){kit_trial_start(10800,sw_mode);continue;}
  }
  if(ch=='7'){if(kit_demo_mode==7)kit_storm_key_on^=1;continue;}
  if(ch=='v'||ch=='b'){kit_demo_begin(ch=='v'?1:2);continue;}
  if(ch=='l'){kit_demo_begin(4);continue;}
  if(ch=='i'){kit_demo_begin(5);continue;}
  if(ch=='k'){blit_fence();gem_cache^=1;continue;}
  if(ch=='e'){blit_fence();lightning_slices^=1;continue;}
  if(ch=='n'){kit_demo_begin(3);continue;}
  /* '9' = siege benchmark: 300 mixed enemies kept alive around an invincible,
     fully maxed player. Every freed slot is refilled, so the load never decays.
     Digits are otherwise unused, so this cannot collide with gameplay input. */
  if(ch=='9'){kit_demo_begin(6);mask=pending_pulse=0;logic_rebase=1;continue;}
  if(ch=='@'){sw_mode=auto_dodge_on=0;god_mode=1;kit_showcase_begin();mask=pending_pulse=0;logic_rebase=1;continue;}
  /* '8' stops the siege refill without changing anything else, so the cost of the
     replacement spawns can be separated from the cost of the 300 live enemies. */
  if(ch=='8'){if(kit_demo_mode==6)kit_siege_refill_off^=1;continue;}
  if(ch=='('){blit_fence();if(B(0x300)==0x56454331u)vector_accel^=1;continue;}
  if(ch=='m'){kit_benchmark();mask=pending_pulse=0;logic_rebase=1;continue;}
  if(ch=='['){blit_fence();tile_enabled^=1;continue;}
  if(ch=='y'){blit_fence();row_pipeline^=1;continue;}
  if(ch=='z'){blit_fence();if(B(0xa0)==0x42475031u)background_pipeline^=1;continue;}
  if(ch=='-'){blit_fence();if(B(0xa8)==0x52445032u)read_pipe2^=1;continue;}
  if(ch=='.'){blit_fence();no_midfence^=1;continue;}
  if(ch=='/'){blit_fence();if(B(0xac)==0x57525032u)write_pipe2^=1;continue;}
  if(ch=='h'){blit_fence();gpu_text^=1;continue;}
  if(ch=='u'){blit_fence();affine_uncached^=1;continue;}
  /* 'f' is the normal confirm/reward key; keep diagnostics off the gameplay path. */
  if(ch=='!'){blit_fence();identity_fast^=1;continue;}
 if(ch=='?'){blit_fence();vid_fast^=1;continue;}
 if(ch==']'){blit_fence();sort_kc^=1;continue;}
 if(ch=='2'){blit_fence();{extern uint32_t g_sp_kit;g_sp_kit^=1;}continue;}
 if(ch=='4'){blit_fence();{extern uint32_t bg_eager;bg_eager^=1;}continue;}
 if(ch=='3'){blit_fence();{extern uint32_t g_sp_full;g_sp_full^=1;{extern uint32_t sp_cell_owner __attribute__((weak));if(&sp_cell_owner)sp_cell_owner=0;}}continue;}
 if(ch=='~'){blit_fence();prof_cmd^=1;continue;}   /* per-command make/submit timing */
 if(ch=='@'){blit_fence();hud_skiptext^=1;continue;}
  if(ch=='j'){present_wait();if(V(0x24)==0x42554633u)triple_buffer^=1;continue;}
  if(ch=='p'){grab_req=1;continue;}
  /* '%' is the game center's cooperative JTAG-capture hold; the Kit needs its
     own hook because it reads keys through kit_input() instead of gc_poll(). */
  if(ch=='%'){gc_hold_request=1;continue;}
  if(ch=='t'){sw_mode=!sw_mode;kit_storm_backend_changed(sw_mode);continue;}
  if(ch=='o'){auto_dodge_on=!auto_dodge_on;continue;}
  if(ch=='g'){god_mode=!god_mode;continue;}
  if(ch=='c'){burst_cap=burst_cap==32?128:(burst_cap==128?256:32);B(0x48)=burst_cap;report(" cap=",burst_cap);continue;}
  if(ch==';'){ring_toggle();continue;}
  if(ch=='r'){kit_demo_mode=0;kit_storm_scan=0;kit_start(kg.character,kg.stage);continue;}
  if(kg.scene==K_RUN){if(ch=='a')pulse|=1;if(ch=='d')pulse|=2;if(ch=='w')pulse|=4;if(ch=='s'||ch=='x')pulse|=8;}
  if(kg.scene==K_MAIN)kit_demo_mode=0;
  kit_input(ch);
 }
 /* FPGA USB gamepad. The Kit has its own input path (it predates GcInput), so
    the shared pad snapshot is folded into the same held-mask/edge form the PC
    controller packets already use: A confirms, Start/Back is the Q action, and
    held directions join the movement mask. */
 pending_pulse=(uint8_t)(pending_pulse|pulse);
 GcPad gp=gc_gamepad();
 mask=(uint8_t)(pad_mask|(gp.pad&15u));
 kit_set_analog(gp.ax,gp.ay);       /* true 360-degree movement from the stick */
 if(kg.scene!=K_RUN){
   if(gp.rise&(GC_LEFT|GC_UP))kit_input('a');
   if(gp.rise&(GC_RIGHT|GC_DOWN))kit_input('d');
 }
 if(gp.rise&GC_A)kit_input('f');
 /* Gamepad X: the same action as the 't' key - switch between the CPU
    software renderer and the BitBlt engine mid-game.  The HUD already shows
    which backend is live and the last measured fps for each. */
 if(gp.rise&GC_X){ sw_mode=!sw_mode; kit_storm_backend_changed(sw_mode); report(" sw=",sw_mode); }
 /* The Kit only hands the display back to the launcher from its own main menu,
    and that path is the Q key handler, not kit_input(): kit_input('q') in
    K_MAIN is a no-op, which is why the gamepad could never leave the Kit. */
 if(gp.back){ if(kg.scene==K_MAIN)kit_return_hub=1; else kit_input('q'); }
 if(kg.scene!=K_RUN)pending_pulse=0;
 int saved_result=kit_save_poll();if(saved_result<0){kg.notice="SAVE FAILED";kg.notice_timer=150;}
 snapshot();
}
