#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/kit/visual.h"
int main(void){
 kit_init(123);kit_start(0,0);int e=kit_spawn(23,kg.x+40*KQ,kg.y);assert(e>=0);
 kit_damage_enemy(e,1,1);assert(kenemies[e].hit==12&&kenemies[e].burn);
 assert(kit_hit_add(12)==0&&kit_hit_add(6)==0xffffff&&kit_hit_add(0)==0);
 kit_visual_step();assert(kenemy_phase[e]);uint16_t phase=kenemy_phase[e];kenemies[e].freeze=10;kit_visual_step();assert(kenemy_phase[e]==phase);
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
 assert(ktrails[shot].count>=2);assert(ktrails[shot].point[(ktrails[shot].head+31)%32].frame==kg.frame);
 puts("Visual lifetime / freeze / slot reuse / cast scale / trails / quit-save PASS");
}
