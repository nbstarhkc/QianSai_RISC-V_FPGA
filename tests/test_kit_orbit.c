#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/kit/visual.h"
static void check_ring(unsigned count){
 unsigned n=0,phase=0;uint16_t angles[32];
 for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive&&kprojectiles[i].skill==KS_CIRCULARMOTION){
  KProjectile *p=&kprojectiles[i];if(!n)phase=p->angle;angles[n++]=(uint16_t)(p->angle-phase);
  int dx=(p->x-kg.x)/KQ,dy=(p->y-kg.y)/KQ;
  assert(dx*dx+dy*dy>=(p->radius-2)*(p->radius-2)&&dx*dx+dy*dy<=(p->radius+2)*(p->radius+2));
 }
 assert(n==count);
 for(unsigned i=0;i<count;i++)assert(angles[i]==(uint16_t)(i*65536u/count));
}
int main(void){
 for(unsigned amount=1;amount<=10;amount++){
  kit_init(123);kit_start(0,0);kg.invincible=1;
  memset(kg.active_level,0,sizeof(kg.active_level));kg.active_level[KS_CIRCULARMOTION]=11;
  kg.attribute[KA_AMOUNT]=(int16_t)(amount-1);kg.attribute[KA_DURATION]=300;kg.attribute[KA_COOLDOWN]=30;
  for(unsigned i=0;i<KIT_WAVES;i++)kg.wave_started[i]=1;
  for(unsigned f=0;f<2000;f++){
   kg.x+=f&1?KQ:-KQ;kg.keys=0;kit_step();check_ring(amount);
   if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');
  }
  kg.evolved[KS_CIRCULARMOTION]=1;kg.cooldown[KS_CIRCULARMOTION]=1;kit_step();check_ring(amount+3);
  for(unsigned f=0;f<500;f++){kit_step();check_ring(amount+3);}
  kg.attribute[KA_AREA]+=20;kg.cooldown[KS_CIRCULARMOTION]=1;kit_step();
  for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive&&kprojectiles[i].skill==KS_CIRCULARMOTION){
   assert(ktrails[i].scale==kprojectiles[i].visual_scale&&ktrails[i].evolved==kprojectiles[i].evolved);
   assert(ktrails[i].count==2);
  }
 }
 /* Radial fireballs also divide the entire circle by the actual count. */
 kit_start(0,0);memset(kg.active_level,0,sizeof(kg.active_level));
 kg.active_level[KS_CIRCULARATTACK]=1;kg.attribute[KA_AMOUNT]=3;kit_step();
 for(unsigned i=0;i<4;i++)assert(kprojectiles[i].angle==i*64u);
 puts("Persistent orbit: 1..13 members, equal phase spacing, recasts, duration/cooldown overlap, evolution and movement PASS");
}
