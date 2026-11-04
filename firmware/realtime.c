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

void frame_rate_rebase(FrameRate *rate,uint32_t now){
 rate->start=now;
 rate->frames=0;
 rate->fps[rate->mode]=0;
}

void frame_rate_reset(FrameRate *rate,uint32_t hz,uint32_t now,unsigned mode){
 rate->hz=hz;
 rate->mode=(uint8_t)(mode!=0);
 rate->fps[0]=rate->fps[1]=0;
 frame_rate_rebase(rate,now);
}

uint8_t frame_rate_select(FrameRate *rate,uint32_t now,unsigned mode){
 mode=mode!=0;
 if(mode==rate->mode)return 0;
 rate->mode=(uint8_t)mode;
 frame_rate_rebase(rate,now);
 return 1;
}

void frame_rate_present(FrameRate *rate,uint32_t now){
 if(!rate->hz)return;
 rate->frames++;
 uint32_t elapsed=now-rate->start;
 if(elapsed>=rate->hz){
  rate->fps[rate->mode]=(uint32_t)((uint64_t)rate->frames*rate->hz/elapsed);
  rate->start=now;
  rate->frames=0;
 }
}
