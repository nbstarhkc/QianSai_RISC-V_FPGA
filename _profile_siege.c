#include <stdio.h>
#include "firmware/kit/runtime.h"
#include "firmware/kit/demo.h"
extern uint32_t kit_probe_cycles[8];
extern uint32_t kit_hit_calls,kit_hit_cells,kit_hit_checks;
extern unsigned kit_siege_kills,kit_siege_spawns;
int main(void){
 kit_init(0x17853921u);kit_demo_begin(6);
 for(unsigned i=0;i<3600;i++){
  kit_demo_step();
  if(kg.scene!=K_RUN){printf("scene=%u at=%u\n",kg.scene,i);return 1;}
  if(i%600==599){
   unsigned live=0;for(unsigned e=0;e<KE_MAX;e++)live+=kenemies[e].alive;
   printf("step=%u live=%u sat=%u shots=%u drops=%u kills=%u spawns=%u hits=%u cells=%u checks=%u\n",
    i+1,live,kg.saturation,kg.alive_shots,kg.alive_drops,kit_siege_kills,kit_siege_spawns,
    kit_hit_calls,kit_hit_cells,kit_hit_checks);
   printf("c=");
   for(unsigned s=0;s<8;s++)printf("%s%u",s?",":"",kit_cpu_cycles[s]);
   printf("\np=");
   for(unsigned s=0;s<8;s++)printf("%s%u",s?",":"",kit_probe_cycles[s]);
   printf("\n");
   for(unsigned s=0;s<8;s++){kit_probe_cycles[s]=0;kit_cpu_cycles[s]=0;}
   kit_siege_kills=0;kit_siege_spawns=0;
   kit_hit_calls=kit_hit_cells=kit_hit_checks=0;
  }
 }
 return 0;
}
