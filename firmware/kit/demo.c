/* Reproducible board diagnostics. V cycles skill galleries, B freezes a
   balanced enemy scene, and N opens a repeatable late-game load. */
#include "demo.h"
#include "visual.h"
#include "../trig.h"
extern void kit_enemy_release(unsigned i);
extern void kit_enemy_activate(unsigned i);
unsigned kit_demo_mode,kit_demo_skill;
static unsigned next_skill;
void kit_demo_begin(unsigned mode){
 kit_start(0,0);kit_demo_mode=mode;kit_demo_skill=next_skill;
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=0;
 if(mode==6){
  /* The menu scene uses the runtime's weighted, all-type 500-enemy setup.
     It stays player-controlled and invincible through kit_stress_active. */
  kit_stress_begin_showcase(KIT_STRESS_TARGET);
  return;
 }
 if(mode==3){
   /* Repeatable late-game load, based on a level-96 skill configuration.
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
  /* Frozen mixed XP field for an identical-frame legacy/cached comparison. */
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
  unsigned demo_count=kit_demo_skill==KS_INSIDESCOPE?1u:4u;
  for(unsigned i=0;i<demo_count;i++){
   KProjectile *p=&kprojectiles[i];p->alive=1;p->skill=(uint8_t)kit_demo_skill;p->x=(kg.cam_x+90+(int)i*150)*KQ;p->y=(kg.cam_y+140)*KQ;
   p->visual_scale=(uint16_t)(kit_demo_skill==KS_RANDOM?64:kit_demo_skill==KS_INSIDESCOPE?384u:192+i*64);p->evolved=i==3;p->life=30;kg.alive_shots++;
   kit_visual_shot(i);
  }
 }else{
  kg.frame=10000;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;
  for(unsigned i=0;i<KIT_GAMEPLAY_ENEMY_CAP;i++){
   int e=kit_spawn(21+i%3,(kg.cam_x+18+(int)(i%24)*26)*KQ,(kg.cam_y+55+(int)(i/24)*17)*KQ);
   if(e>=0){kenemies[e].vx=i&1?-1:1;kenemy_phase[e]=(uint16_t)(i*237);}
  }
 }
}
void kit_demo_step(void){
 if(kit_demo_mode==6){
  if(kg.scene==K_RUN)kit_step();
  return;
 }
 if(kit_demo_mode==3){kg.invincible=1;kg.autopilot=1;kit_step();return;}
 if(kit_demo_mode!=1||kg.scene!=K_RUN)return;
 kg.frame++;kit_visual_step();
 for(unsigned i=0;i<4;i++){
  KProjectile *p=&kprojectiles[i];unsigned angle=(kg.frame/2+i*64)&255;
  if(!p->alive)continue;
  p->vx=trig_cos[angle>>1]*4;p->vy=trig_sin[angle>>1]*4;
  p->angle=(uint16_t)(p->skill==KS_CIRCULARMOTION?angle<<8:angle);p->age++;p->life=(uint16_t)(30-kg.frame%30);
  p->x=(kg.cam_x+90+(int)i*150)*KQ+trig_cos[angle>>1]*12;p->y=(kg.cam_y+140)*KQ+trig_sin[angle>>1]*12;
  if(p->skill==KS_CIRCULARMOTION){p->x=kg.x+trig_sin[angle>>1]*64;p->y=kg.y+trig_cos[angle>>1]*64;}
  if(p->skill==KS_INSIDESCOPE){p->x=kg.x;p->y=kg.y;}
  if(p->age==1)kit_visual_shot(i);else kit_visual_sample(i);
 }
 kenemies[4].hit=(uint16_t)(12-kg.frame%13);kg.player_hit=(uint8_t)(12-kg.frame%13);
 if(kg.frame%36==1&&kenemies[5].alive){kit_visual_death(5);kit_enemy_release(5);kg.alive_enemies--;}
 if(kg.frame%36==20&&!kenemies[5].alive)kit_enemy_activate(5);
}
