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

/* Completed-frame rate for each renderer. A mode switch or capture pause starts
   a fresh window, so one renderer's pixels never enter the other's reading. */
typedef struct {
 uint32_t start,frames,hz,fps[2];
 uint8_t mode;
} FrameRate;
void frame_rate_reset(FrameRate *rate,uint32_t hz,uint32_t now,unsigned mode);
void frame_rate_rebase(FrameRate *rate,uint32_t now);
uint8_t frame_rate_select(FrameRate *rate,uint32_t now,unsigned mode);
void frame_rate_present(FrameRate *rate,uint32_t now);

#endif
