/* Reproducible board diagnostics. V cycles skill galleries; B freezes an
   identical 384-enemy scene for cache-on/off timing; N runs a late-game
   siege load. Never enabled at boot. */
#include "demo.h"
#include "visual.h"
#include "../trig.h"
extern void kit_enemy_release(unsigned i);
#ifndef KIT_HOST
#include "../game.h"
extern void report(const char *s,uint32_t v);
#endif
unsigned kit_demo_mode,kit_demo_skill;
KitShowcase kit_showcase KDDR;
static void showcase_step(void);

/* ---- sprite storm / 60 FPS limit search ------------------------------- */
unsigned kit_storm_n,kit_storm_max[2],kit_storm_fail,kit_storm_scan;
unsigned kit_storm_key_on;
int16_t kit_storm_key_x[KIT_STORM_KEY_COUNT];
int16_t kit_storm_key_y[KIT_STORM_KEY_COUNT];
int8_t kit_storm_key_vx[KIT_STORM_KEY_COUNT];
int8_t kit_storm_key_vy[KIT_STORM_KEY_COUNT];
extern const uint32_t kit_player_frames[] __attribute__((weak));
#ifndef KIT_HOST
extern void sync_cache(void);
extern void barrier(void);
extern void blit_textures_changed(void);
#endif
static unsigned storm_backend;
static unsigned storm_frames,storm_work_sum,storm_missed,storm_eng_sum,storm_cmd_sum,storm_warm;
/* Scan results are buffered and printed only after the scan stops.  UART
   traffic during the 60-frame window is itself a millisecond-scale perturbance
   (and was measured to cause the first drops near the limit). */
#define STORM_LOG_MAX 128u
typedef struct {uint16_t n,max,fail;uint16_t miss,ok,step;uint32_t work,eng,cmd;} StormLog;
static StormLog storm_log[STORM_LOG_MAX] __attribute__((section(".ddr_bss")));
static unsigned storm_log_n;
static void storm_log_add(unsigned n,uint32_t work,uint32_t eng,uint32_t cmd,
                          unsigned miss,unsigned ok,unsigned mx,unsigned fail,unsigned step){
 if(storm_log_n>=STORM_LOG_MAX)return;
 StormLog *e=&storm_log[storm_log_n++];
 e->n=(uint16_t)n;e->work=work;e->eng=eng;e->cmd=cmd;e->miss=(uint16_t)miss;
 e->ok=(uint16_t)ok;e->max=(uint16_t)mx;e->fail=(uint16_t)fail;e->step=(uint16_t)step;
}
static void storm_log_dump(void){
#ifndef KIT_HOST
 for(unsigned i=0;i<storm_log_n;i++){
  StormLog *e=&storm_log[i];
  report("\r\nSTORMS n=",e->n);
  report(" work=",e->work);
  report(" work_us=",e->work/100u);
  report(" eng=",e->eng);
  report(" cmd=",e->cmd);
  report(" miss=",e->miss);
  report(" ok=",e->ok);
  report(" max=",e->max);
  report(" fail=",e->fail);
  report(" step=",e->step);
 }
#endif
 storm_log_n=0;
}
static uint32_t storm_seed=0x51ed270bu;
static uint32_t storm_rand(void){
 storm_seed^=storm_seed<<13;storm_seed^=storm_seed>>17;storm_seed^=storm_seed<<5;
 return storm_seed;
}
/* Preserve the measured mix: this stride visits only types 3, 10 and 17. */
static unsigned storm_type(unsigned i){return (i*7u+3u)%21u;}
void kit_storm_set(unsigned n){
 if(n>KE_MAX)n=KE_MAX;
 unsigned count=0;
 for(unsigned i=0;i<KE_MAX;i++){
  if(!kenemies[i].alive)continue;
  if(count<n){count++;continue;}
  kenemies[i].alive=0;kit_enemy_release(i);kg.alive_enemies--;
 }
 while(count<n){
  unsigned type=storm_type(count);
  int32_t x=(kg.cam_x+24+(int32_t)(storm_rand()%(KVIEW_W-48u)))*KQ;
  int32_t y=(kg.cam_y+KPLAY_TOP+8+(int32_t)(storm_rand()%(KPLAY_BOTTOM-KPLAY_TOP-16u)))*KQ;
  int e=kit_spawn(type,x,y);
  if(e<0)break;
  int16_t v=(int16_t)(64u+storm_rand()%160u);
  kenemies[e].vx=(storm_rand()&1u)?(int16_t)-v:v;
  kenemies[e].vy=(storm_rand()&1u)?(int16_t)-v:v;
  kenemies[e].age=(uint16_t)(storm_rand()%480u);
  kenemy_phase[e]=(uint16_t)storm_rand();
  kenemy_facing[e]=(uint8_t)(storm_rand()&1u);
  count++;
 }
 kit_storm_n=count;
}
static void storm_key_init(void){
 kit_storm_key_on=1;
 for(unsigned i=0;i<KIT_STORM_KEY_COUNT;i++){
  kit_storm_key_x[i]=(int16_t)(16u+i*76u);
  kit_storm_key_y[i]=(int16_t)(72u+(i%3u)*112u);
  kit_storm_key_vx[i]=(int8_t)((i&1u)?1:-1);
  kit_storm_key_vy[i]=(int8_t)((i&2u)?1:-1);
 }
#ifndef KIT_HOST
 if(!kit_player_frames)return;
 volatile uint32_t *dst=(volatile uint32_t *)(uintptr_t)KIT_STORM_KEY_TEX;
 for(unsigned i=0;i<64u*64u;i++){
  uint32_t p=kit_player_frames[i];
  /* Preserve visible pixels and their alpha; replace only the transparent
     background with the magenta key. */
  unsigned a=p>>24;
  dst[i]=a?(((a+1u)/2u)<<24)|(p&0x00ffffffu):0xffff00ffu;
 }
 sync_cache();barrier();blit_textures_changed();
#endif
}
void kit_storm_reset(void){
 kit_trial_active=kit_trial_frozen=kit_trial_game=0;
 kit_trial_fps_x100[0]=kit_trial_fps_x100[1]=0;
 kit_trial_hp=5;kit_trial_hits=kit_trial_score=kit_trial_moves=kit_trial_deaths=0;
 kit_storm_n=KIT_STORM_HW_BASE;kit_storm_max[0]=kit_storm_max[1]=0;
 kit_storm_fail=kit_storm_scan=0;storm_backend=0;
 storm_frames=storm_work_sum=storm_missed=storm_eng_sum=storm_cmd_sum=0;storm_warm=0;storm_seed=0x51ed270bu;
}
void kit_storm_begin(unsigned sw){
 kit_trial_active=kit_trial_frozen=kit_trial_game=0;
 kit_trial_fps_x100[0]=kit_trial_fps_x100[1]=0;
 kit_trial_hp=5;kit_trial_hits=kit_trial_score=kit_trial_moves=kit_trial_deaths=0;
 kit_start(0,0);
 kit_demo_mode=7;kit_demo_skill=0;
 kg.invincible=1;kg.autopilot=0;kg.xp_need=0x7fffffffu;kg.level=99;
 for(unsigned i=0;i<KPROP_MAX;i++){kprops[i].alive=0;kprops[i].fade=0;}
 for(unsigned i=0;i<KP_MAX;i++)kprojectiles[i].alive=0;
 for(unsigned i=0;i<KD_MAX;i++)kdrops[i].alive=0;
 for(unsigned i=0;i<KFX_MAX;i++)keffects[i].life=0;
 kg.alive_shots=kg.alive_drops=0;
 kit_visual_reset();
 storm_backend=sw;
 kit_storm_max[0]=kit_storm_max[1]=0;kit_storm_fail=kit_storm_scan=0;
 storm_frames=storm_work_sum=storm_missed=storm_eng_sum=storm_cmd_sum=0;storm_warm=0;storm_seed=0x51ed270bu;
 kit_storm_n=sw?KIT_STORM_SW_BASE:KIT_STORM_HW_BASE;
 kit_storm_set(kit_storm_n);
 storm_key_init();
}
void kit_storm_scan_toggle(unsigned sw){
 if(kit_demo_mode!=7)return;
 if(kit_storm_scan){kit_storm_scan=0;storm_log_dump();return;}
 storm_backend=sw?1u:0u;
 storm_log_n=0;
 kit_storm_scan=1;kit_storm_fail=0;kit_storm_max[sw?1:0]=0;
 storm_frames=storm_work_sum=storm_missed=storm_eng_sum=storm_cmd_sum=0;
 storm_warm=KIT_STORM_WARMUP;
 kit_storm_n=sw?KIT_STORM_SW_BASE:KIT_STORM_HW_BASE;
 kit_storm_set(kit_storm_n);
}
void kit_storm_backend_changed(unsigned sw){
 if(sw>1)return;
 storm_backend=sw;
 /* Keep the same population when switching renderers: the whole point of the
    one-key toggle is an apples-to-apples CPU/FPGA frame. */
 if(kit_demo_mode!=7)return;
 if(kit_storm_scan)storm_log_dump();
 kit_storm_scan=0;storm_warm=0;
 storm_frames=storm_work_sum=storm_missed=storm_eng_sum=storm_cmd_sum=0;
}
void kit_storm_tick(uint32_t work_cycles,uint32_t missed_frames,
                    uint32_t eng_cycles,uint32_t commands,unsigned sw){
 if(kit_demo_mode!=7||!kit_storm_scan)return;
 if(sw!=storm_backend){kit_storm_backend_changed(sw);return;}
 if(storm_warm){storm_warm--;return;}
 storm_work_sum+=work_cycles;storm_missed+=missed_frames;
 storm_eng_sum+=eng_cycles;storm_cmd_sum+=commands;
 if(++storm_frames<KIT_STORM_PHASE)return;
 unsigned idx=sw?1u:0u;
 unsigned avg=storm_work_sum/KIT_STORM_PHASE;
 unsigned stable=(avg<=KIT_STORM_FRAME_CYCLES)&&!storm_missed;
 unsigned tested=kit_storm_n;(void)tested;
 if(stable){
  kit_storm_max[idx]=kit_storm_n;
  if(kit_storm_n<KE_MAX){
   unsigned step=sw?KIT_STORM_SW_STEP:KIT_STORM_HW_STEP;
   kit_storm_set(kit_storm_n+step);
   storm_warm=KIT_STORM_WARMUP;
  }else kit_storm_scan=0;
 }else{
  kit_storm_fail=kit_storm_n;kit_storm_scan=0;
  unsigned restore=kit_storm_max[idx];
  if(!restore)restore=sw?KIT_STORM_SW_BASE:KIT_STORM_HW_BASE;
  kit_storm_set(restore);
 }
 /* Buffer this plateau; no UART until the whole scan ends. */
 storm_log_add(tested,avg,storm_eng_sum/KIT_STORM_PHASE,
               storm_cmd_sum/KIT_STORM_PHASE,storm_missed,stable,
               kit_storm_max[idx],kit_storm_fail,
               sw?KIT_STORM_SW_STEP:KIT_STORM_HW_STEP);
 if(!kit_storm_scan)storm_log_dump();
 storm_frames=storm_work_sum=storm_missed=storm_eng_sum=storm_cmd_sum=0;
}

/* Siege load: a fixed population of mixed enemies is kept alive so the cost
   does not decay as the maxed build clears the field. Every slot freed by a
   kill is refilled on the next step, so measured time stays representative. */
#define KIT_SIEGE_TARGET 300u
static unsigned siege_live;
/* Kill and refill rates, so the measured load can be stated as an actual
   turnover (kills/s at target population) instead of being attributed to the
   enemy count alone. A maxed build kills far faster than a normal run, and the
   replacement spawn is part of the load this scenario is meant to capture. */
unsigned kit_siege_kills,kit_siege_spawns,kit_siege_refill_off;
/* Local RNG: demo.c is the only user and must not perturb kg.random, whose
   sequence the shipped game's spawns draw from. */
static uint32_t siege_rand(void){
 static uint32_t s=0x9e3779b9u;
 s^=s<<13;s^=s>>17;s^=s<<5;return s;
}
static unsigned siege_type(unsigned n){return (n*7u+3u)%KIT_ENEMIES;}
static void siege_refill(void){
 if(!kit_demo_mode)return;
 /* spawn_waves() re-derives wave_pending from its curves on every step, so a
    one-shot suppression cannot stop it. Hold the population exactly at the
    target instead: retire the surplus the shipped producers added this step,
    then refill whatever the maxed build killed, so the crowd is always exactly
    KIT_SIEGE_TARGET and every death is matched by one replacement. */
 unsigned over=kg.alive_enemies>KIT_SIEGE_TARGET?kg.alive_enemies-KIT_SIEGE_TARGET:0;
 if(over)for(unsigned i=KE_MAX;i--&&over;){
  if(!kenemies[i].alive)continue;
  kenemies[i].alive=0;kit_enemy_release(i);kg.alive_enemies--;over--;
 }
 if(kit_siege_refill_off)return;
 siege_live=kg.alive_enemies;
 for(unsigned i=0;siege_live<KIT_SIEGE_TARGET&&i<KE_MAX;i++)if(!kenemies[i].alive){
  unsigned a=siege_rand()&255u,r=560u+(siege_rand()%65u);
  int e=kit_spawn(siege_type(i+kg.frame),kg.x+(int32_t)trig_cos[a>>1]*r,kg.y+(int32_t)trig_sin[a>>1]*r);
  if(e<0)break;
  siege_live++;kit_siege_spawns++;
 }
}
static void siege_seed(void){
 for(unsigned i=0;i<KIT_SIEGE_TARGET;i++){
  unsigned a=i*256u/KIT_SIEGE_TARGET,r=520u+(i%7u)*24u;
  if(kit_spawn(siege_type(i),kg.x+(int32_t)trig_cos[a>>1]*r,kg.y+(int32_t)trig_sin[a>>1]*r)<0)break;
 }
}
static unsigned next_skill;
void kit_demo_begin(unsigned mode){
 kit_storm_scan=0;
 kit_start(0,0);kit_demo_mode=mode;kit_demo_skill=next_skill;
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=0;
 if(mode==6){
  /* Late-game siege: every skill and passive maxed, player invincible and
     driven by the built-in autopilot, and a constant 300-enemy mixed crowd
     that respawns on death so the load never decays. Frame counter advances by
     one per step (not a fixed late-game stamp) so wave and endless production
     is measured against a live, always-full population instead of a frozen
     scene. XP demand is parked out of reach so a level-up can never interrupt
     the measurement by opening the draft screen. */
  for(unsigned i=0;i<9;i++)kg.active_level[i]=11;
  for(unsigned i=0;i<14;i++)kg.passive_level[i]=kit_powers[i].max_level;
  for(unsigned i=0;i<9;i++)kg.evolved[i]=1;
  kg.character=2;kg.level=99;kg.hp=kg.maxhp=180;kg.xp=0;kg.xp_need=0x7fffffffu;
  /* Use the real maximum permanent powers.  A blanket 200% multiplier is not
     equivalent: Amount is an additive count and Cooldown/Armor are reductions. */
  for(unsigned i=0;i<14;i++)kg.attribute[i]=(int16_t)((i==KA_RECOVERY||i==KA_AMOUNT)?0:100);
  for(unsigned i=0;i<14;i++){int v=0;
   for(unsigned l=0;l<kit_powers[i].max_level;l++)v+=kit_powers[i].value[l];
   if(i==KA_HPMAX)kg.maxhp=(int16_t)(kg.maxhp+v);
   else kg.attribute[i]=(int16_t)(kg.attribute[i]+v);
  }
  kg.hp=kg.maxhp;
  kg.invincible=1;kg.autopilot=1;
  siege_seed();
  siege_live=kg.alive_enemies;
 }
 if(mode==3){
  /* Repeatable late-game load, based on the user's level-96 skill build.
     Normal boot/input never enables this diagnostic. */
  static const uint8_t skills[]={0,1,3,4,6,8},passives[]={0,2,5,6,8,12};
  static const int16_t attributes[]={175,70,100,5,80,170,170,130,6,120,150,150,200,130};
  for(unsigned i=0;i<9;i++)kg.active_level[i]=0;
  for(unsigned i=0;i<6;i++){kg.active_level[skills[i]]=11;kg.passive_level[passives[i]]=5;}
  for(unsigned i=0;i<14;i++)kg.attribute[i]=attributes[i];
  kg.evolved[1]=kg.evolved[6]=1;kg.character=2;kg.level=96;kg.hp=kg.maxhp=180;
  kg.frame=8u*60u*60u;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;kg.chest_frame=kg.frame;
  for(unsigned i=0;i<KIT_WAVES;i++)kg.wave_started[i]=kit_waves[i].start<=kg.frame;
  for(unsigned i=0;i<80;i++)kit_spawn(22+i%6,(kg.cam_x+20+(int)(i%16)*40)*KQ,(kg.cam_y+58+(int)(i/16)*52)*KQ);
  for(unsigned i=0;i<KD_MAX;i++)kdrops[i]=(KDrop){(kg.cam_x+(int)(i%32)*20)*KQ,(kg.cam_y+48+(int)(i/32)*17)*KQ,40,1,0,0};
  kg.alive_drops=KD_MAX;
 }else if(mode==5){
  /* Frozen mixed XP field for identical-frame legacy/cached rendering A/B. */
  kg.frame=10000;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;
  for(unsigned i=0;i<256;i++)kit_spawn(21+i%3,(kg.cam_x+20+(int)(i%16)*40)*KQ,(kg.cam_y+52+(int)(i/16)*17)*KQ);
  for(unsigned i=0;i<KD_MAX;i++)kdrops[i]=(KDrop){(kg.cam_x+(int)(i%32)*21)*KQ+73,
   (kg.cam_y-4+(int)(i/32)*24)*KQ+121,40,1,(uint8_t)(i&1),0};
  kg.alive_drops=KD_MAX;
 }else if(mode==4){
  kg.frame=10000;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;kg.active_level[KS_RANDOM]=11;kg.evolved[KS_RANDOM]=1;
  for(unsigned i=0;i<256;i++)kit_spawn(21+i%3,(kg.cam_x+20+(int)(i%16)*40)*KQ,(kg.cam_y+52+(int)(i/16)*17)*KQ);
  for(unsigned i=0;i<12;i++){
   KProjectile *p=&kprojectiles[i];p->alive=1;p->skill=KS_RANDOM;p->life=18;
   p->visual_scale=256;p->x=(kg.cam_x+48+(int)(i%6)*108)*KQ;p->y=(kg.cam_y+190+(int)(i/6)*112)*KQ;kg.alive_shots++;
  }
 }else if(mode==1){
  next_skill=(next_skill+1)%9;
  for(unsigned i=0;i<8;i++){
   int e=kit_spawn(23+i%5,(kg.cam_x+65+i*73)*KQ,(kg.cam_y+278)*KQ);
   if(e>=0){kenemies[e].burn=i==1;kenemies[e].slow=i==2;kenemies[e].freeze=i==3;kenemies[e].hit=i==4?6:0;kenemies[e].vx=i&1?-32:32;}
  }
  for(unsigned i=0;i<4;i++){
   KProjectile *p=&kprojectiles[i];p->alive=1;p->skill=(uint8_t)kit_demo_skill;p->x=(kg.cam_x+90+(int)i*150)*KQ;p->y=(kg.cam_y+140)*KQ;
   p->visual_scale=(uint16_t)(kit_demo_skill==KS_RANDOM?64:kit_demo_skill==KS_INSIDESCOPE?96+i*32:192+i*64);p->evolved=i==3;p->life=30;kg.alive_shots++;
   kit_visual_shot(i);
  }
 }else{
  kg.frame=10000;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;
  for(unsigned i=0;i<KE_MAX;i++){
   int e=kit_spawn(21+i%3,(kg.cam_x+18+(int)(i%24)*26)*KQ,(kg.cam_y+55+(int)(i/24)*17)*KQ);
   if(e>=0){kenemies[e].vx=i&1?-1:1;kenemy_phase[e]=(uint16_t)(i*237);}
  }
 }
}
void kit_demo_step(void){
 if(kit_demo_mode==8){showcase_step();return;}
 if(kit_demo_mode==7){
  if(kit_trial_frozen)return;
  /* Fixed crowd movement. Optional dodge/collect gameplay below adds contact
     damage and pickup scoring, while the visual-only mode skips those rules. */
  kit_visual_step();
  /* The player is controllable (WASD/stick); the camera stays fixed so the
     stress population cannot leave the screen while the operator moves. */
  int32_t dx=((kg.keys&2u)!=0)-((kg.keys&1u)!=0);
  int32_t dy=((kg.keys&8u)!=0)-((kg.keys&4u)!=0);
  int32_t mvx,mvy;
  if(kg.analog_x||kg.analog_y){mvx=kg.analog_x*2;mvy=kg.analog_y*2;}
  else{mvx=dx*2*KQ;mvy=dy*2*KQ;}
  int32_t pl=(kg.cam_x+24)*KQ,pr=(kg.cam_x+KVIEW_W-24)*KQ;
  int32_t pt=(kg.cam_y+KPLAY_TOP+8)*KQ,pb=(kg.cam_y+KPLAY_BOTTOM-8)*KQ;
  kg.x=kg.x+mvx;kg.y=kg.y+mvy;
  if(kg.x<pl)kg.x=pl;
  if(kg.x>pr)kg.x=pr;
  if(kg.y<pt)kg.y=pt;
  if(kg.y>pb)kg.y=pb;
  if(mvx)kg.facing=mvx<0;
  if(mvx||mvy)kit_trial_moves++;
  unsigned touch=0;
  int32_t left=(kg.cam_x+24)*KQ,right=(kg.cam_x+KVIEW_W-24)*KQ;
  int32_t top=(kg.cam_y+KPLAY_TOP+8)*KQ,bottom=(kg.cam_y+KPLAY_BOTTOM-8)*KQ;
  for(unsigned i=0;i<KE_MAX;i++)if(kenemies[i].alive){
   KEnemy *e=&kenemies[i];
   e->x+=e->vx;e->y+=e->vy;
   if(e->x<left){e->x=left;e->vx=(int16_t)-e->vx;}
   if(e->x>right){e->x=right;e->vx=(int16_t)-e->vx;}
   if(e->y<top){e->y=top;e->vy=(int16_t)-e->vy;}
   if(e->y>bottom){e->y=bottom;e->vy=(int16_t)-e->vy;}
   e->age++;
   if(kit_trial_game){
    int32_t ex=(e->x-kg.x)/KQ,ey=(e->y-kg.y)/KQ;
    if(ex*ex+ey*ey<16*16)touch=1;
   }
  }
  if(kit_trial_game&&touch&&kg.frame%60u==0){
   kit_trial_hits++;
   if(kit_trial_hp)kit_trial_hp--;
   if(!kit_trial_hp){kit_trial_deaths++;kit_trial_hp=5;kit_trial_score=0;}
  }
  for(unsigned i=0;i<KIT_STORM_KEY_COUNT;i++){
   int16_t x=kit_storm_key_x[i]+kit_storm_key_vx[i];
   int16_t y=kit_storm_key_y[i]+kit_storm_key_vy[i];
   if(x<0){x=0;kit_storm_key_vx[i]=(int8_t)-kit_storm_key_vx[i];}
   if(x>KVIEW_W-64){x=KVIEW_W-64;kit_storm_key_vx[i]=(int8_t)-kit_storm_key_vx[i];}
   if(y<KPLAY_TOP){y=KPLAY_TOP;kit_storm_key_vy[i]=(int8_t)-kit_storm_key_vy[i];}
   if(y>KVIEW_H-64){y=KVIEW_H-64;kit_storm_key_vy[i]=(int8_t)-kit_storm_key_vy[i];}
   kit_storm_key_x[i]=x;kit_storm_key_y[i]=y;
   if(kit_trial_game){
    int32_t px=kg.x/KQ-kg.cam_x,py=kg.y/KQ-kg.cam_y;
    int32_t dx=px-(x+32),dy=py-(y+32);
    if(dx*dx+dy*dy<24*24){
     kit_trial_score++;
     kit_storm_key_x[i]=(int16_t)(storm_rand()%(KVIEW_W-64u));
     kit_storm_key_y[i]=(int16_t)(KPLAY_TOP+storm_rand()%(KPLAY_BOTTOM-KPLAY_TOP-64u));
    }
   }
  }
  kg.frame++;
  return;
 }
 if(kit_demo_mode==6){
  kg.invincible=1;kg.autopilot=1;
  /* The shipped wave and endless producers are driven off kg.frame, which this
     diagnostic stamps at zero so the whole 31-wave table and the endless
     backlog would all fire at once. Their output would then stack on top of the
     fixed siege crowd and saturate the slot pool, hiding the fixed-300 load this
     scenario exists to measure. Suppress them for the diagnostic and let the
     siege refill be the only producer. */
  for(unsigned i=0;i<KIT_WAVES;i++)kg.wave_pending[i]=0;
  kg.endless_pending=0;
  unsigned kills_before=kg.kills;
  kit_step();
  kit_siege_kills+=kg.kills-kills_before;
  /* A reward screen would freeze the simulation and end the measurement. XP is
     parked out of reach, but a chest drop can still open one, so resolve it
     immediately the same way the confirm key does. */
  if(kg.scene==K_DRAFT||kg.scene==K_CHEST){for(unsigned i=0;i<kg.offer_count;i++)kit_upgrade(kg.offers[i]);kg.scene=K_RUN;kg.selection=0;}
  /* The maxed build clears the field continuously; top the crowd back up to the
     fixed target so the measured frame cost reflects a full 300-enemy siege
     rather than a field that empties out over the run. */
  if(kg.scene==K_RUN)siege_refill();
  return;
 }
 if(kit_demo_mode==3){kg.invincible=1;kg.autopilot=1;kit_step();return;}
 if(kit_demo_mode!=1||kg.scene!=K_RUN)return;
 kg.frame++;kit_visual_step();
 for(unsigned i=0;i<4;i++){
  KProjectile *p=&kprojectiles[i];unsigned angle=(kg.frame/2+i*64)&255;
  p->vx=trig_cos[angle>>1]*4;p->vy=trig_sin[angle>>1]*4;
  p->angle=(uint16_t)(p->skill==KS_CIRCULARMOTION?angle<<8:angle);p->age++;p->life=(uint16_t)(30-kg.frame%30);
  p->x=(kg.cam_x+90+(int)i*150)*KQ+trig_cos[angle>>1]*12;p->y=(kg.cam_y+140)*KQ+trig_sin[angle>>1]*12;
  if(p->skill==KS_CIRCULARMOTION){p->x=kg.x+trig_sin[angle>>1]*64;p->y=kg.y+trig_cos[angle>>1]*64;}
  if(p->age==1)kit_visual_shot(i);else kit_visual_sample(i);
 }
 kenemies[4].hit=(uint16_t)(12-kg.frame%13);kg.player_hit=(uint8_t)(12-kg.frame%13);
 if(kg.frame%36==1){kit_visual_death(5);kenemies[5].alive=0;kit_enemy_release(5);kg.alive_enemies--;}
 if(kg.frame%36==20){kenemies[5].alive=1;kg.alive_enemies++;}
}

/* Separate staged encounter, with normal combat and original enemy health.
   No storm movement, fabricated kills or XP injection. Invulnerability is an
   explicit screenshot setting, displayed in the captured HUD. */
#define SHOWCASE_ENEMIES 180u
static uint32_t showcase_seed;
static unsigned showcase_rand(void){
 showcase_seed^=showcase_seed<<13;showcase_seed^=showcase_seed>>17;showcase_seed^=showcase_seed<<5;
 return showcase_seed;
}
static void showcase_refill(void){
 static const uint8_t melee[]={0,1,2,3,7,9,10,13,14,18,19,22,23,24,25,26,27};
 while(kg.alive_enemies<SHOWCASE_ENEMIES){
  unsigned a=showcase_rand()&255u;
  unsigned rx=220u+showcase_rand()%80u,ry=130u+showcase_rand()%52u;
  unsigned type=melee[showcase_rand()%sizeof(melee)];
  int e=kit_spawn(type,kg.x+(int32_t)trig_cos[a>>1]*(int32_t)rx,
                      kg.y+(int32_t)trig_sin[a>>1]*(int32_t)ry);
  if(e<0)break;
  kenemy_phase[e]=(uint16_t)showcase_rand();
 }
}
void kit_showcase_begin(void){
 kit_storm_reset();kit_start(2,0);kit_demo_mode=8;
 kg.invincible=1;kg.autopilot=kg.keys=0;kg.analog_x=kg.analog_y=0;kg.fixed_encounter=1;
 kg.level=1;kg.xp=0;kg.xp_need=100;kg.maxhp=100;
 for(unsigned a=0;a<14;a++){
  int v=(a==KA_RECOVERY||a==KA_AMOUNT)?0:100;
  for(unsigned l=0;l<kit_powers[a].max_level;l++)v+=kit_powers[a].value[l];
  for(unsigned l=0;l<kit_attributes[a].count;l++)v+=kit_attributes[a].upgrade[l];
  kg.passive_level[a]=kit_attributes[a].count;
  if(a==KA_HPMAX){kg.maxhp=(int16_t)v;kg.attribute[a]=100;}
  else kg.attribute[a]=(int16_t)v;
 }
 kg.hp=kg.maxhp;
 for(unsigned i=0;i<9;i++){kg.active_level[i]=11;kg.evolved[i]=1;kg.cooldown[i]=1;}
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=0;
 showcase_seed=0x631927abu;showcase_refill();
 kit_showcase=(KitShowcase){0};
#ifndef KIT_HOST
 kit_showcase.last=tick();
#endif
}
static void showcase_rewards(void){
 if(kg.scene==K_DRAFT){kit_upgrade(kg.offers[0]);kg.scene=K_RUN;kg.selection=0;}
 if(kg.scene==K_CHEST){for(unsigned i=0;i<kg.offer_count;i++)kit_upgrade(kg.offers[i]);kg.scene=K_RUN;kg.selection=0;}
}
static void showcase_step(void){
 kg.keys=kg.autopilot=0;kg.invincible=1;kg.analog_x=kg.analog_y=0;
 if(kit_showcase.done||kg.frame>=3600u)return;
 showcase_rewards();
 for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive)kdrops[i].pull=1;
 kit_step();showcase_rewards();
 if(kg.scene==K_RUN)showcase_refill();
}
void kit_showcase_tick(uint32_t work,uint32_t missed,uint32_t engine){
 if(kit_demo_mode!=8||kit_showcase.done)return;
 uint32_t now=kit_showcase.last;
#ifndef KIT_HOST
 now=tick();
#else
 now+=KIT_STORM_FRAME_CYCLES;
#endif
 kit_showcase.elapsed+=(uint32_t)(now-kit_showcase.last);kit_showcase.last=now;
 kit_showcase.frames++;kit_showcase.work_sum+=work;kit_showcase.engine_sum+=engine;
 kit_showcase.missed+=missed;if(work>kit_showcase.peak)kit_showcase.peak=work;
 if((uint32_t)(now-kit_showcase.last_rate)>=100000000u||kit_showcase.elapsed>=6000000000ull){
  kit_showcase.work=(uint32_t)(kit_showcase.work_sum/kit_showcase.frames);
  kit_showcase.engine=(uint32_t)(kit_showcase.engine_sum/kit_showcase.frames);
  kit_showcase.fps100=(uint32_t)((uint64_t)kit_showcase.frames*10000000000ull/kit_showcase.elapsed);
  kit_showcase.last_rate=now;
 }
 if(kit_showcase.elapsed<6000000000ull||kg.frame<3600u)return;
 kit_showcase.done=1;
#ifndef KIT_HOST
 kit_showcase.underflow=V(0x18);kit_showcase.axi=V(0x1c);
 report("\r\nSHOWCASE elapsed_hi=",(uint32_t)(kit_showcase.elapsed>>32));
 report(" elapsed_lo=",(uint32_t)kit_showcase.elapsed);report(" frames=",kit_showcase.frames);
 report(" game_frames=",kg.frame);report(" fps100=",kit_showcase.fps100);
 report(" work=",kit_showcase.work);report(" engine=",kit_showcase.engine);report(" peak=",kit_showcase.peak);
 report(" missed=",kit_showcase.missed);report(" enemies=",kg.alive_enemies);report(" shots=",kg.alive_shots);
 report(" drops=",kg.alive_drops);report(" kills=",kg.kills);report(" pickups=",kg.collected);
 report(" level=",kg.level);report(" xp=",kg.xp);report(" gold=",kg.gold);report(" hp=",(unsigned)kg.hp);
 report(" player_x=",(unsigned)kg.x);report(" player_y=",(unsigned)kg.y);
 report(" invincible=",kg.invincible);report(" uf=",kit_showcase.underflow);report(" axi=",kit_showcase.axi);
#endif
}

unsigned kit_trial_active,kit_trial_frozen,kit_trial_game;
unsigned kit_trial_hp,kit_trial_hits,kit_trial_score,kit_trial_moves,kit_trial_deaths;
unsigned kit_trial_fps_x100[2];
typedef struct {
 uint64_t work,elapsed,eng;
 unsigned frames,target,warm,last,miss,peak,backend,n,game,frozen,key;
 unsigned moves,hits,score,deaths;
 uint32_t scene_hash;
} Trial;
static Trial trial __attribute__((section(".gcram")));
static uint32_t trial_hash_bytes(uint32_t h,const void *data,unsigned bytes){
 const unsigned char *p=data;
 while(bytes--){h^=*p++;h*=16777619u;}
 return h;
}
uint32_t kit_trial_scene_hash(void){
 /* Hash simulation/render inputs only, never backend-specific render caches.
    Called outside timed frames, to prove a frozen CPU/HW pair kept its scene. */
 uint32_t h=2166136261u;
#define TRIAL_HASH(object) h=trial_hash_bytes(h,&(object),sizeof(object))
 TRIAL_HASH(kg);TRIAL_HASH(kenemies);TRIAL_HASH(kenemy_phase);TRIAL_HASH(kenemy_facing);
 TRIAL_HASH(kprojectiles);TRIAL_HASH(kdrops);TRIAL_HASH(keffects);TRIAL_HASH(kprops);
 TRIAL_HASH(kdeaths);TRIAL_HASH(ktrails);
 TRIAL_HASH(kit_storm_key_x);TRIAL_HASH(kit_storm_key_y);
 TRIAL_HASH(kit_storm_key_vx);TRIAL_HASH(kit_storm_key_vy);
#undef TRIAL_HASH
 return h;
}
void kit_trial_start(unsigned frames,unsigned sw){
 trial=(Trial){0};trial.target=frames;trial.warm=10;trial.backend=sw;
 trial.n=kit_storm_n;trial.game=kit_trial_game;trial.frozen=kit_trial_frozen;
 trial.key=kit_storm_key_on;
 trial.moves=kit_trial_moves;trial.hits=kit_trial_hits;
 trial.score=kit_trial_score;trial.deaths=kit_trial_deaths;
 kit_storm_scan=0;kit_trial_active=1;
}
void kit_trial_tick(uint32_t work,uint32_t missed,uint32_t eng,unsigned sw){
 if(!kit_trial_active)return;
#ifndef KIT_HOST
 unsigned now=tick();
#else
 unsigned now=trial.last+1666667u;
#endif
 if(sw!=trial.backend||kit_storm_n!=trial.n||kit_trial_game!=trial.game||
    kit_trial_frozen!=trial.frozen||kit_storm_key_on!=trial.key||kit_demo_mode!=7){
  kit_trial_active=0;
#ifndef KIT_HOST
  report("\r\nACCEPT aborted=",1);
#endif
  return;
 }
 if(trial.warm){
  if(trial.warm==10){
   trial.scene_hash=kit_trial_scene_hash();
#ifndef KIT_HOST
   now=tick(); /* nine more warm frames absorb hashing and cache effects */
#endif
  }
  trial.warm--;trial.last=now;return;
 }
 trial.elapsed+=(uint32_t)(now-trial.last);trial.last=now;
 trial.work+=work;trial.eng+=eng;trial.miss+=missed;
 if(work>trial.peak)trial.peak=work;
 if(++trial.frames<trial.target)return;
 kit_trial_active=0;
 kit_trial_fps_x100[sw]=(unsigned)((uint64_t)trial.frames*10000000000ull/trial.elapsed);
#ifndef KIT_HOST
 report("\r\nACCEPT n=",trial.n);report(" sw=",trial.backend);
 report(" game=",trial.game);report(" frozen=",trial.frozen);report(" key=",trial.key);
 report(" frames=",trial.frames);report(" elapsed_hi=",(unsigned)(trial.elapsed>>32));
 report(" elapsed_lo=",(unsigned)trial.elapsed);report(" work=",(unsigned)(trial.work/trial.frames));
 report(" peak=",trial.peak);report(" eng=",(unsigned)(trial.eng/trial.frames));
 report(" miss=",trial.miss);report(" fps100=",kit_trial_fps_x100[sw]);
 report(" moves=",kit_trial_moves-trial.moves);report(" hits=",kit_trial_hits-trial.hits);
 report(" score=",kit_trial_score);report(" deaths=",kit_trial_deaths-trial.deaths);
 report(" hp=",kit_trial_hp);report(" uf=",V(0x18));report(" axi=",V(0x1c));
 report(" x=",(unsigned)kg.x);report(" y=",(unsigned)kg.y);
 report(" scene_begin=",trial.scene_hash);report(" scene_end=",kit_trial_scene_hash());
 report(" sim_frame=",kg.frame);report(" visible=",kit_live_count());
#endif
}
