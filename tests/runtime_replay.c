/* Cross-version replay oracle. Hash all gameplay and visual state after every
   step. Notice pointers are omitted because code placement is not game state. */
#include <stdio.h>
#include <inttypes.h>
#include "../firmware/kit/runtime.h"
#include "../firmware/kit/demo.h"
#include "../firmware/kit/visual.h"
static uint64_t hash_bytes(uint64_t h,const void *data,unsigned n){
 const uint8_t *p=data;while(n--)h=(h^*p++)*UINT64_C(1099511628211);return h;
}
static void snapshot(unsigned scene,unsigned step){
 KState copy=kg;copy.notice=0;
 uint64_t h=hash_bytes(UINT64_C(14695981039346656037),&copy,sizeof(copy));
#define HASH(a) h=hash_bytes(h,a,sizeof(a))
 HASH(kenemies);HASH(kprojectiles);HASH(kdrops);HASH(keffects);HASH(kprops);
 HASH(kdeaths);HASH(ktrails);HASH(kenemy_phase);HASH(kenemy_facing);
#undef HASH
 printf("%u %u %016" PRIx64 "\n",scene,step,h);
}
int main(void){
 for(unsigned scenario=0;scenario<5;scenario++){
  kit_init(0x17853921u+scenario);kit_demo_begin(3);kg.invincible=1;kg.autopilot=scenario==0;
  if(scenario){
   kg.x=(scenario&1?40:KIT_MAP_W-40)*KQ;kg.y=(scenario&2?56:KIT_MAP_H-56)*KQ;
   kg.cam_x=scenario&1?0:KIT_MAP_W-KVIEW_W;kg.cam_y=scenario&2?0:KIT_MAP_H-KVIEW_H;
   for(unsigned i=0;i<KE_MAX;i++){
    if(kenemies[i].alive)kenemies[i].alive=0;
   }
   kg.alive_enemies=0;
   for(unsigned i=0;i<KE_MAX;i++)kit_spawn(i%KIT_ENEMIES,
    (kg.cam_x-24+(int)(i%24)*30)*KQ+(int)(i%256),
    (kg.cam_y+20+(int)(i/24)*22)*KQ+(int)((i*29)%256));
  }
  for(unsigned step=0;step<2400;step++){
   if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');
   kit_set_keys((uint8_t)(1u<<((step/113+scenario)%4)));
   if(step%211==0){kit_input('q');kit_step();snapshot(scenario,step+10000);kit_input('q');}
   kit_step();snapshot(scenario,step);
  }
 }
 return 0;
}
