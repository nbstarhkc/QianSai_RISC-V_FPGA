#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/kit/visual.h"
#include "../firmware/affine.h"
int main(void){
 for(unsigned type=0;type<KIT_ENEMIES;type++)for(unsigned phase=0;phase<256;phase++){
  int32_t bob,shear;kit_enemy_wobble(type,phase,&bob,&shear);
  assert(!shear&&bob%KQ==0&&bob>=-KQ&&bob<=KQ);
  const KitSprite *s=&kit_sprites[kit_enemy_defs[type].sprite];Affine a;
  assert(affine_make(&a,s->w,s->h,200*KQ,160*KQ+bob,s->w*KQ,s->h*KQ,0,0,shear));
  assert(a.du==65536&&a.dv==0&&a.ru==0&&a.rv==65536);
 }
 kit_init(123);kit_start(0,0);int e=kit_spawn(23,kg.x+40*KQ,kg.y);assert(e>=0);
 kit_damage_enemy(e,1,1);assert(kenemies[e].hit==12&&kenemies[e].burn);
 assert(kit_hit_add(12)==0&&kit_hit_add(6)==0xffffff&&kit_hit_add(0)==0);
 kit_visual_step();assert(kenemy_phase[e]);uint16_t phase=kenemy_phase[e];kenemies[e].freeze=10;kit_visual_step();assert(kenemy_phase[e]==phase);
 kenemies[e].vx=-40;kit_visual_step();assert(kenemy_facing[e]);
 kenemies[e].vx=0;kit_visual_step();assert(kenemy_facing[e]);
 kenemies[e].vx=40;kit_visual_step();assert(!kenemy_facing[e]);
 kit_damage_enemy(e,50000,0);assert(!kenemies[e].alive&&kdeaths[0].life==18);
 assert(kit_spawn(23,kg.x+80*KQ,kg.y)==e);assert(kdeaths[0].x==kg.x+40*KQ&&kenemy_phase[e]==0);
 for(unsigned i=0;i<18;i++)kit_visual_step();
 assert(!kdeaths[0].life);
 kg.gold=321;uint32_t saved=ksave.gold;
 kit_input('q');kit_input('d');kit_input('f');assert(kg.scene==K_QUIT);
 kit_input('f');assert(kg.scene==K_PAUSE&&ksave.gold==saved);
 kit_input('d');kit_input('f');kit_input('d');kit_input('f');assert(kg.scene==K_MAIN&&ksave.gold==saved+321&&kg.gold==0);
 kit_start(0,0);kg.active_level[0]=1;kg.attribute[KA_AREA]=200;kit_step();
 unsigned shot=KP_MAX;for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive){shot=i;break;}assert(shot<KP_MAX);
 unsigned scale=kprojectiles[shot].visual_scale;assert(scale>=512);kg.attribute[KA_AREA]=300;kit_step();assert(kprojectiles[shot].visual_scale==scale);
 assert(ktrails[shot].count>=2);assert(ktrails[shot].point[(ktrails[shot].head+KTRAIL_POINTS-1)%KTRAIL_POINTS].frame==kg.frame);
 for(unsigned skill=0;skill<9;skill++)for(unsigned evolved=0;evolved<2;evolved++){
  unsigned last=89;
  for(unsigned age=0;age<32;age++){
   uint32_t color=kit_trail_color(skill,evolved,age);unsigned alpha=color>>24;
   assert(alpha<=88&&alpha<=last);last=alpha;
   if(age>=kit_trail_duration(skill))assert(!color);
   if(alpha&&evolved&&skill==KS_CIRCULARMOTION)assert((color&0xffffff)==0xffff00);
  }
  if(kit_trail_duration(skill)){
   int32_t small=kit_trail_width(skill,256,0),large=kit_trail_width(skill,512,0);
   assert(large>=small&&large>4*KQ);
   int32_t last_width=large;
   for(unsigned age=0;age<=kit_trail_duration(skill);age++){
    int32_t width=kit_trail_width(skill,512,age);assert(width<=last_width&&width>=0);last_width=width;
   }
   assert(!last_width);
  }
 }
 kit_start(0,0);memset(kg.active_level,0,sizeof(kg.active_level));kg.active_level[KS_CIRCULARMOTION]=1;
 kg.attribute[KA_AMOUNT]=3;kg.invincible=1;kit_step();
 for(unsigned i=0;i<4;i++){
  KProjectile *p=&kprojectiles[i];assert(p->alive&&p->skill==KS_CIRCULARMOTION&&p->vx==0&&p->vy==0);
  KTrail *t=&ktrails[i];assert(t->count==2);
  int dx=(t->point[0].x-kg.x)/KQ,dy=(t->point[0].y-kg.y)/KQ;
  assert(dx*dx+dy*dy>=62*62&&dx*dx+dy*dy<=65*65);
 }
 for(unsigned frame=0;frame<60;frame++){
  kg.x+=KQ;kg.y+=KQ/2;kit_step();
  for(unsigned i=0;i<4;i++){
   int dx=(kprojectiles[i].x-kg.x)/KQ,dy=(kprojectiles[i].y-kg.y)/KQ;
   assert(dx*dx+dy*dy>=62*62&&dx*dx+dy*dy<=65*65);
  }
 }
 puts("Visual lifetime / freeze / slot reuse / cast scale / trails / quit-save PASS");
}
