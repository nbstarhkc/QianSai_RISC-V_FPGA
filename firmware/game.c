/* Sapphire input adapter for the portable Kit simulation. */
#include "game.h"
#include "tile.h"
#include "kit/save.h"
#include "kit/demo.h"
extern unsigned kit_siege_refill_off;
extern uint32_t vector_accel;
uint32_t score,level,kills,xp,xp_need,health,game_over,menu_open;
int32_t player_x,player_y,cam_x,cam_y;
uint32_t god_mode,sw_mode,auto_dodge_on,burst_cap=128,rx_count;
uint32_t load_avg,load_peak,eng_mark;
static uint8_t mask,board_mask,pending_pulse;
uint32_t logic_rebase;
static void snapshot(void){
 score=kg.gold;level=kg.level;kills=kg.kills;xp=kg.xp;xp_need=kg.xp_need;health=(uint32_t)kg.hp;
 game_over=kg.scene==K_DEAD||kg.scene==K_WIN;menu_open=kg.scene!=K_RUN;
 player_x=kg.x/KQ;player_y=kg.y/KQ;cam_x=kg.cam_x;cam_y=kg.cam_y;
}
void reset_game(void){kit_init(0x17853921);report("save_load=",(uint32_t)kit_save_load());report("save_gold=",ksave.gold);report("save_characters=",ksave.unlocked);snapshot();}
void step_game(void){kg.invincible=(uint8_t)god_mode;kg.autopilot=(uint8_t)auto_dodge_on;kit_set_keys(mask|board_mask|pending_pulse);pending_pulse=0;if(kit_demo_mode)kit_demo_step();else kit_step();snapshot();}
void auto_dodge(void){} /* Applied once by kit_step(). */
uint32_t live_count(void){return kit_live_count();}
uint32_t count_enemies(void){return kg.alive_enemies;}
uint32_t count_bullets(void){return kg.alive_shots;}
uint32_t count_drops(void){return kg.alive_drops;}
void handle_input(void){
 static uint8_t escape,prev_buttons;uint8_t pulse=0;
 while((U(4)>>24)!=0u){char ch=(char)(U(0)&255u);rx_count++;
  if(escape){
   uint8_t next=(uint8_t)ch&15u,rising=next&~mask;mask=next;escape=0;
   if(kg.scene!=K_RUN){if(rising&5u)kit_input('a');if(rising&10u)kit_input('d');}
   continue;
  }
  if(ch=='*'){escape=1;continue;}
  if(ch>='A'&&ch<='Z')ch=(char)(ch+'a'-'A');
  if(ch=='v'||ch=='b'){kit_demo_begin(ch=='v'?1:2);continue;}
  if(ch=='l'){kit_demo_begin(4);continue;}
  if(ch=='i'){kit_demo_begin(5);continue;}
  if(ch=='k'){blit_fence();gem_cache^=1;continue;}
  if(ch=='e'){blit_fence();lightning_slices^=1;continue;}
  if(ch=='n'){kit_demo_begin(3);continue;}
  /* '9' = siege benchmark: 300 mixed enemies kept alive around an invincible,
     fully maxed player. Every freed slot is refilled, so the load never decays.
     Digits are otherwise unused, so this cannot collide with gameplay input. */
  if(ch=='9'){kit_demo_begin(6);mask=board_mask=pending_pulse=0;logic_rebase=1;continue;}
  /* '8' stops the siege refill without changing anything else, so the cost of the
     replacement spawns can be separated from the cost of the 300 live enemies. */
  if(ch=='8'){if(kit_demo_mode==6)kit_siege_refill_off^=1;continue;}
  if(ch=='('){blit_fence();if(B(0x300)==0x56454331u)vector_accel^=1;continue;}
  if(ch=='m'){kit_benchmark();mask=board_mask=pending_pulse=0;logic_rebase=1;continue;}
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
 if(ch=='~'){blit_fence();prof_cmd^=1;continue;}   /* per-command make/submit timing */
 if(ch=='@'){blit_fence();hud_skiptext^=1;continue;}
  if(ch=='j'){present_wait();if(V(0x24)==0x42554633u)triple_buffer^=1;continue;}
  if(ch=='p'){grab_req=1;continue;}
  if(ch=='t'){sw_mode=!sw_mode;continue;}
  if(ch=='o'){auto_dodge_on=!auto_dodge_on;continue;}
  if(ch=='g'){god_mode=!god_mode;continue;}
  if(ch=='c'){burst_cap=burst_cap==128?32:128;B(0x48)=burst_cap;continue;}
  if(ch==';'){ring_toggle();continue;}
  if(ch=='r'){kit_demo_mode=0;kit_start(kg.character,kg.stage);continue;}
  if(kg.scene==K_RUN){if(ch=='a')pulse|=1;if(ch=='d')pulse|=2;if(ch=='w')pulse|=4;if(ch=='s'||ch=='x')pulse|=8;}
  if(kg.scene==K_MAIN)kit_demo_mode=0;
  kit_input(ch);
 }
 uint8_t buttons=(uint8_t)(~REG(SYSTEM_GPIO_0_IO_CTRL))&7u,newly=buttons&~prev_buttons;prev_buttons=buttons;
 if(kg.scene==K_RUN){board_mask=buttons&3u;pending_pulse|=pulse;if(newly&4u)kit_input('q');}
 else{board_mask=0;if(newly&1u)kit_input('a');if(newly&2u)kit_input('d');if(newly&4u)kit_input('f');}
 if(kg.scene!=K_RUN)pending_pulse=0;
 int saved_result=kit_save_poll();if(saved_result<0){kg.notice="SAVE FAILED";kg.notice_timer=150;}
 snapshot();
}
