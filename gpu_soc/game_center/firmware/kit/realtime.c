#include "realtime.h"

void realtime_reset(Realtime *clock,uint32_t frame_cycles,uint8_t max_steps){
 clock->frame_cycles=frame_cycles;
 clock->max_steps=max_steps;
 clock->clamped_frames=0;
 /* Start with one due tick so the first rendered frame is fully initialized. */
 clock->remainder=max_steps?frame_cycles:0;
}

uint8_t realtime_add(Realtime *clock,uint32_t elapsed){
 if(!clock->frame_cycles||!clock->max_steps)return 0;
 uint64_t limit=(uint64_t)clock->frame_cycles*clock->max_steps;
 uint64_t total=(uint64_t)clock->remainder+elapsed;
 /* Include the fractional tick in the cap; widen before adding so even
    elapsed=UINT32_MAX cannot wrap. Report overload instead of hiding it. */
 if(total>limit){total=limit;clock->clamped_frames++;}
 uint8_t steps=0;
 /* Bounded subtraction avoids a software 64-bit divide on RV32IM. */
 while(total>=clock->frame_cycles){total-=clock->frame_cycles;steps++;}
 clock->remainder=(uint32_t)total;
 return steps;
}
