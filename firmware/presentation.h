#ifndef PRESENTATION_H
#define PRESENTATION_H
#include "game.h"
#include "gc_common.h"
#define SOLID_BACKGROUND_COUNT 3u
/* Live filming mode, deliberately separate from the HUD-free benchmark. */
typedef struct {
 unsigned demo,sw,n,size_index,background,menu;
 uint32_t fps100[2],work100[2],valid[2];
 uint64_t elapsed,work;
 uint32_t frames,miss,warm;
} Presentation;
void gc_run_presentation(uint32_t *fb);
void presentation_reset(Presentation *p,unsigned demo);
/* 0=unchanged, 1=backend, 2=load, 3=other demo, 4=menu, 5=background. */
unsigned presentation_action(Presentation *p,const GcInput *in);
void presentation_sample(Presentation *p,uint32_t elapsed,uint32_t work,uint32_t miss);
void solid_live_reset(unsigned n,unsigned size);
void solid_live_set_background(unsigned background);
void solid_live_frame(uint32_t fb,unsigned n,unsigned size,unsigned sw);
#endif
