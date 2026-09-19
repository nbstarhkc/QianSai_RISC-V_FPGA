/* Reproducible board diagnostics. V cycles skill galleries; B freezes an
   identical 384-enemy scene for cache-on/off timing; N runs a late-game
   siege load. Never enabled at boot. */
#include "demo.h"
#include "visual.h"
#include "../trig.h"
extern void kit_enemy_release(unsigned i);
unsigned kit_demo_mode,kit_demo_skill;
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
