#ifndef TILE_H
#define TILE_H
#include <stdint.h>
#include "affine.h"
#define TILE_BASE 0x00600000u
#define TILE_COLS 80u
#define TILE_ROWS 64u
#define TILE_STRIDE (TILE_COLS*4u)
/* Tile recording is pure CPU bookkeeping (the engine never reads this list), so
   it lives in the high DDR scratch region rather than taking 300 KiB of the
   five-megabyte window the affine engine can address. */
#define GCRAM __attribute__((section(".gcram")))
extern uint32_t tile_present,tile_enabled,tile_recording;
extern uint32_t tile_commands,tile_references,tile_fallbacks;
/* Last complete world frame, unlike the averaged world_ticks report. */
extern uint32_t tile_build_ticks,tile_play_ticks;
void tile_begin(uint32_t framebuffer,unsigned software);
void tile_end(void);
void tile_phase(unsigned phase);
int tile_record_blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                     uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags);
int tile_record_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add);
#endif
