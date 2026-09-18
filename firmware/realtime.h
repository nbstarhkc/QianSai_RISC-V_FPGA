#ifndef REALTIME_H
#define REALTIME_H
#include <stdint.h>

/* Fixed-rate simulation scheduler. The accumulator is deliberately bounded:
   if rendering falls far behind, gameplay never spins forever trying to catch
   up and one slow frame cannot create an ever larger backlog. */
typedef struct {
 uint32_t remainder;
 uint32_t frame_cycles;
 uint32_t clamped_frames;
 uint8_t max_steps;
} Realtime;

void realtime_reset(Realtime *clock,uint32_t frame_cycles,uint8_t max_steps);
uint8_t realtime_add(Realtime *clock,uint32_t elapsed);

#endif
