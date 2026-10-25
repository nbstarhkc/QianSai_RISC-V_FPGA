#ifndef KIT_DEMO_H
#define KIT_DEMO_H
#include <stdint.h>
extern unsigned kit_demo_mode,kit_demo_skill;
void kit_demo_begin(unsigned mode);
void kit_demo_step(void);

/* Full-screen sprite storm on the Kit's own enemy art.  It is deliberately not
   split-screen: `T' (or gamepad X) switches the whole frame between the CPU
   software renderer and the FPGA engine.  `5' runs the automatic 60 FPS search;
   `0' enters/leaves the storm.  The search is per backend, and the CPU result is
   normally zero because the Kit's software ground pass alone misses 60 FPS. */
#define KIT_STORM_HW_BASE 64u
#define KIT_STORM_HW_STEP 4u
#define KIT_STORM_SW_BASE 16u
#define KIT_STORM_SW_STEP 2u
#define KIT_STORM_WARMUP  10u     /* discard spawn/retire + HUD transition */
#define KIT_STORM_PHASE   60u     /* frames averaged per scan step */
#define KIT_STORM_FRAME_CYCLES 1666667u /* 100 MHz / 60 Hz */

/* Magenta-backed, alpha-edged copy of the Kit player frame.  It is drawn with
   OP_BLEND + key=magenta, so the same sprites demonstrate both high-level
   requirements.  0x7B0000..0x7B4000 is the free gap before BM_TEX. */
#define KIT_STORM_KEY_TEX 0x007B0000u
#define KIT_STORM_KEY_COUNT 8u
extern int16_t kit_storm_key_x[KIT_STORM_KEY_COUNT];
extern int16_t kit_storm_key_y[KIT_STORM_KEY_COUNT];
extern int8_t  kit_storm_key_vx[KIT_STORM_KEY_COUNT];
extern int8_t  kit_storm_key_vy[KIT_STORM_KEY_COUNT];
extern unsigned kit_storm_key_on;

extern unsigned kit_storm_n;          /* current target sprite count */
extern unsigned kit_storm_max[2];     /* best N at 60 FPS: [0]=FPGA, [1]=CPU */
extern unsigned kit_storm_fail;       /* first count that missed 60 FPS, 0=none */
extern unsigned kit_storm_scan;       /* 1 while the automatic search runs */
void kit_storm_begin(unsigned sw);
void kit_storm_set(unsigned n);
void kit_storm_scan_toggle(unsigned sw);
void kit_storm_backend_changed(unsigned sw);
void kit_storm_tick(uint32_t work_cycles,uint32_t missed_frames,
                    uint32_t eng_cycles,uint32_t commands,unsigned sw);
void kit_storm_reset(void);
/* Competition acceptance: fixed-load wall-clock windows and dodge/collect game.
   6 toggles gameplay; | freezes the world for same-state CPU/HW comparison;
   { / } adjust N by four; < / > by one; comma measures 60 frames;
   = measures 120 frames; + measures 10800 frames. */
extern unsigned kit_trial_active,kit_trial_frozen,kit_trial_game;
extern unsigned kit_trial_hp,kit_trial_hits,kit_trial_score,kit_trial_moves,kit_trial_deaths;
extern unsigned kit_trial_fps_x100[2];
void kit_trial_start(unsigned frames,unsigned sw);
void kit_trial_tick(uint32_t work,uint32_t missed,uint32_t eng,unsigned sw);
uint32_t kit_trial_scene_hash(void);
/* Isolated full-combat screenshot encounter. Freeze at game time 60 seconds,
   after at least 60 wall seconds; show both clocks and actual presentation FPS. */
typedef struct {
 uint64_t elapsed,work_sum,engine_sum;
 uint32_t last,frames,fps100,work,engine,peak,missed,underflow,axi;
 uint32_t last_rate,rate_frames;
 unsigned done;
} KitShowcase;
extern KitShowcase kit_showcase;
void kit_showcase_begin(void);
void kit_showcase_tick(uint32_t work,uint32_t missed,uint32_t engine);
#endif
