#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/realtime.h"
#include "../firmware/kit/runtime.h"

static KState reference;
static void run_schedule(unsigned render_ticks){
 Realtime clock;realtime_reset(&clock,100,8);
 kit_init(12345);kit_start(0,0);kg.invincible=1;kit_set_keys(2);
 for(unsigned steps=realtime_add(&clock,0);steps;steps--)kit_step();
 for(unsigned time=0;time<18000;time+=render_ticks)
  for(unsigned steps=realtime_add(&clock,render_ticks);steps;steps--)kit_step();
 assert(clock.clamped_frames==0);
 assert(kg.frame==181);
 if(render_ticks==100)reference=kg;
 else assert(memcmp(&reference,&kg,sizeof(kg))==0);
}

static void expect(Realtime *clock,uint32_t elapsed,uint8_t steps,uint32_t remainder){
 assert(realtime_add(clock,elapsed)==steps);
 assert(clock->remainder==remainder);
}

int main(void){
 Realtime clock;
 realtime_reset(&clock,10,4);
 /* reset deliberately schedules the first simulation tick immediately. */
 expect(&clock,0,1,0);
 expect(&clock,9,0,9);
 expect(&clock,1,1,0);
 expect(&clock,25,2,5);

 /* A slow render catches up from the real elapsed time, retaining the
    fractional part for the next frame. */
 expect(&clock,35,4,0);
 /* Existing remainder is included in the catch-up limit. */
 expect(&clock,5,0,5);
 expect(&clock,100,4,0);
 expect(&clock,0,0,0);

 /* Invalid configurations are inert and never divide by zero. */
 realtime_reset(&clock,0,4); expect(&clock,100,0,0);
 realtime_reset(&clock,10,0); expect(&clock,100,0,0);
 realtime_reset(&clock,10,4);expect(&clock,UINT32_MAX,4,0);
 assert(clock.clamped_frames==1);
 realtime_reset(&clock,UINT32_MAX,4);expect(&clock,UINT32_MAX,2,0);
 /* Identical input/time at 120, 60, 30, 20 and 10 render FPS: compare the
    actual game state, including movement, timers, RNG and wave spawning. */
 run_schedule(100);run_schedule(50);run_schedule(200);run_schedule(300);run_schedule(600);
 uint32_t frame=kg.frame;kit_input('q');assert(kg.scene==K_PAUSE);
 for(unsigned i=0;i<600;i++)kit_step();
 assert(kg.frame==frame);kit_input('q');kit_step();assert(kg.frame==frame+1);
 frame=kg.frame;kit_open_draft();
 for(unsigned i=0;i<8;i++)kit_step();
 assert(kg.scene==K_DRAFT&&kg.frame==frame);kit_input('f');
 assert(kg.scene==K_RUN);kit_step();assert(kg.frame==frame+1);
 frame=kg.frame;kit_open_chest();
 for(unsigned i=0;i<8;i++)kit_step();
 assert(kg.scene==K_CHEST&&kg.frame==frame);kit_input('f');
 assert(kg.scene==K_RUN);
 puts("Realtime scheduler PASS");
 return 0;
}
