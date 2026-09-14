/* Reproducible board diagnostics. V cycles skill galleries; B freezes an
   identical 384-enemy scene for cache-on/off timing. Never enabled at boot. */
#include "demo.h"
#include "visual.h"
#include "../trig.h"
unsigned kit_demo_mode,kit_demo_skill;
static unsigned next_skill;
void kit_demo_begin(unsigned mode){
 kit_start(0,0);kit_demo_mode=mode;kit_demo_skill=next_skill;
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=0;
 if(mode==1){
  next_skill=(next_skill+1)%9;
  for(unsigned i=0;i<8;i++){
   int e=kit_spawn(23+i%5,(kg.cam_x+65+i*73)*KQ,(kg.cam_y+278)*KQ);
   if(e>=0){kenemies[e].burn=i==1;kenemies[e].slow=i==2;kenemies[e].freeze=i==3;kenemies[e].hit=i==4?6:0;kenemies[e].vx=i&1?-1:1;}
  }
  for(unsigned i=0;i<4;i++){
   KProjectile *p=&kprojectiles[i];p->alive=1;p->skill=(uint8_t)kit_demo_skill;p->x=(kg.cam_x+90+(int)i*150)*KQ;p->y=(kg.cam_y+140)*KQ;
   p->visual_scale=(uint16_t)(kit_demo_skill==KS_RANDOM?64:kit_demo_skill==KS_INSIDESCOPE?96+i*32:192+i*64);p->evolved=i==3;p->life=30;kg.alive_shots++;
   kit_visual_shot(i);
  }
 }else{
  kg.frame=10000;
  for(unsigned i=0;i<KE_MAX;i++){
   int e=kit_spawn(21+i%3,(kg.cam_x+18+(int)(i%24)*26)*KQ,(kg.cam_y+55+(int)(i/24)*17)*KQ);
   if(e>=0){kenemies[e].vx=i&1?-1:1;kenemy_phase[e]=(uint16_t)(i*237);}
  }
 }
}
void kit_demo_step(void){
 if(kit_demo_mode!=1||kg.scene!=K_RUN)return;
 kg.frame++;kit_visual_step();
 for(unsigned i=0;i<4;i++){
  KProjectile *p=&kprojectiles[i];unsigned angle=(kg.frame/2+i*64)&255;
  p->vx=trig_cos[angle>>1]*4;p->vy=trig_sin[angle>>1]*4;
  p->angle=(uint16_t)(p->skill==KS_CIRCULARMOTION?angle<<8:angle);p->age++;p->life=(uint16_t)(30-kg.frame%30);
  p->x=(kg.cam_x+90+(int)i*150)*KQ+trig_cos[angle>>1]*12;p->y=(kg.cam_y+140)*KQ+trig_sin[angle>>1]*12;
  kit_visual_sample(i);
 }
 kenemies[4].hit=(uint16_t)(12-kg.frame%13);kg.player_hit=(uint8_t)(12-kg.frame%13);
 if(kg.frame%36==1){kit_visual_death(5);kenemies[5].alive=0;kg.alive_enemies--;}
 if(kg.frame%36==20){kenemies[5].alive=1;kg.alive_enemies++;}
}
