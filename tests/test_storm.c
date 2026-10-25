/* Host coverage for the Kit sprite-storm count/scan state machine.  The board
   loop supplies work/missed per frame; this test feeds synthetic phases so the
   max-at-60 logic is deterministic. */
#include <assert.h>
#include <stdio.h>
#include "../firmware/kit/visual.h"
#include "../firmware/game.h"
#include "../firmware/kit/demo.h"

uint32_t affine_present=1,affine_uncached,row_pipeline=1,background_pipeline=1;
uint32_t read_pipe2,write_pipe2,dual_sample,bg_eager,burst_cap;
uint32_t god_mode,eng_cycles,trail_ticks,blit_cmds;
uint32_t tick(void){return 0;}
void sync_cache(void){}
void blit_textures_changed(void){}
void barrier(void){}
void report(const char *s,uint32_t n){(void)s;(void)n;}
void blit_fence(void){}
void blit_batch_begin(void){}
void blit_batch_end(void){}
void blit_sample(void){}
void blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
          uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags){
 (void)op;(void)src;(void)dst;(void)w;(void)h;(void)ss;(void)ds;(void)color;(void)key;(void)flags;
}
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t color){
 (void)fb;(void)x;(void)y;(void)w;(void)h;(void)color;
}
void blit_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 (void)src;(void)fb;(void)a;(void)tint;(void)add;
}
void blit_affine_scalars(uint32_t src,uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,
 int32_t u,int32_t v,int32_t du,int32_t dv,int32_t ru,int32_t rv,
 uint32_t twth,uint32_t tint,uint32_t add){
 (void)src;(void)fb;(void)x;(void)y;(void)w;(void)h;(void)u;(void)v;(void)du;(void)dv;
 (void)ru;(void)rv;(void)twth;(void)tint;(void)add;
}

static void frames(uint32_t work,uint32_t missed,unsigned sw,unsigned n){
 for(unsigned i=0;i<n;i++)kit_storm_tick(work,missed,0,0,sw);
}
int main(void){
 kit_init(12345);
 kit_storm_begin(0);
 assert(kit_demo_mode==7);
 assert(kit_storm_n==KIT_STORM_HW_BASE);
 assert(kg.alive_enemies==KIT_STORM_HW_BASE);
 kit_storm_set(128);
 assert(kit_storm_n==128);
 assert(kg.alive_enemies==128);
 kit_storm_set(KIT_STORM_HW_BASE);
 assert(kg.alive_enemies==KIT_STORM_HW_BASE);

 kit_storm_scan_toggle(0);
 assert(kit_storm_scan==1);
 assert(kit_storm_n==KIT_STORM_HW_BASE);
 frames(KIT_STORM_FRAME_CYCLES,0,0,KIT_STORM_WARMUP+KIT_STORM_PHASE);
 assert(kit_storm_max[0]==KIT_STORM_HW_BASE);
 assert(kit_storm_n==KIT_STORM_HW_BASE+KIT_STORM_HW_STEP);
 frames(KIT_STORM_FRAME_CYCLES,0,0,KIT_STORM_WARMUP+KIT_STORM_PHASE);
 assert(kit_storm_max[0]==KIT_STORM_HW_BASE+KIT_STORM_HW_STEP);
 unsigned failed=kit_storm_n;
 frames(KIT_STORM_FRAME_CYCLES+1,0,0,KIT_STORM_WARMUP+KIT_STORM_PHASE);
 assert(kit_storm_scan==0);
 assert(kit_storm_fail==failed);
 assert(kit_storm_n==kit_storm_max[0]);

 /* The one-key backend switch keeps the same population. */
 kit_storm_backend_changed(1);
 assert(kit_storm_n==kit_storm_max[0]);
 assert(kit_storm_scan==0);
 kit_storm_backend_changed(0);
 assert(kit_storm_n==kit_storm_max[0]);

 kit_storm_scan_toggle(1);
 assert(kit_storm_scan==1);
 assert(kit_storm_n==KIT_STORM_SW_BASE);
 frames(KIT_STORM_FRAME_CYCLES,3,1,KIT_STORM_WARMUP+KIT_STORM_PHASE);
 assert(kit_storm_scan==0);
 assert(kit_storm_max[1]==0);
 assert(kit_storm_fail==KIT_STORM_SW_BASE);
 assert(kit_storm_n==KIT_STORM_SW_BASE);

 kit_storm_backend_changed(0);
 assert(kit_storm_n==KIT_STORM_SW_BASE);
 assert(kg.alive_enemies==KIT_STORM_SW_BASE);
 /* Expanded pool must really allocate beyond the old 384-object cap. */
 kit_storm_set(512);assert(kg.alive_enemies==512);
 kit_trial_game=1;kit_trial_frozen=0;
 kg.keys=2;unsigned previous_moves=kit_trial_moves;
 kit_demo_step();assert(kit_trial_moves>previous_moves);
 /* A colliding enemy causes gameplay feedback on a cooldown tick. */
 kg.keys=0;kg.analog_x=kg.analog_y=0;kg.frame=60;
 kenemies[0].x=kg.x;kenemies[0].y=kg.y;kenemies[0].vx=kenemies[0].vy=0;
 unsigned previous_hits=kit_trial_hits,previous_hp=kit_trial_hp;
 kit_demo_step();assert(kit_trial_hits==previous_hits+1&&kit_trial_hp==previous_hp-1);
 kit_storm_key_x[0]=(int16_t)(kg.x/KQ-kg.cam_x-32);
 kit_storm_key_y[0]=(int16_t)(kg.y/KQ-kg.cam_y-32);
 kit_storm_key_vx[0]=kit_storm_key_vy[0]=0;
 kit_demo_step();assert(kit_trial_score>0);
 kit_trial_frozen=1;unsigned f=kg.frame;kit_demo_step();assert(kg.frame==f);
 uint32_t frozen_hash=kit_trial_scene_hash();
 kit_trial_start(60,0);
 for(unsigned i=0;i<69;i++)kit_trial_tick(1000000,0,700000,0);
 assert(kit_trial_active);
 kit_trial_tick(1000000,0,700000,0);
 assert(!kit_trial_active&&kit_trial_fps_x100[0]==5999);
 kit_storm_backend_changed(1);assert(kit_trial_scene_hash()==frozen_hash);
 kit_trial_start(60,1);
 for(unsigned i=0;i<70;i++)kit_trial_tick(1000000,0,0,1);
 assert(!kit_trial_active&&kit_trial_scene_hash()==frozen_hash);
 kenemy_phase[0]++;assert(kit_trial_scene_hash()!=frozen_hash);kenemy_phase[0]--;
 kit_trial_start(120,0);
 for(unsigned i=0;i<130;i++)kit_trial_tick(1000000,0,700000,0);
 assert(!kit_trial_active&&kit_trial_fps_x100[0]==5999);
 kit_trial_start(120,0);kit_trial_tick(1000000,0,700000,1);
 assert(!kit_trial_active);
 kit_showcase_begin();assert(kit_demo_mode==8&&kg.alive_enemies==180);
 for(unsigned i=0;i<9;i++)assert(kg.active_level[i]==11&&kg.evolved[i]);
 for(unsigned i=0;i<14;i++)assert(kg.passive_level[i]==kit_attributes[i].count);
 int32_t center_x=kg.x,center_y=kg.y;
 for(unsigned i=0;i<600;i++){kg.keys=15;kg.autopilot=1;kit_demo_step();}
 assert(kg.x==center_x&&kg.y==center_y&&kg.invincible&&kg.scene==K_RUN);
 assert(kg.kills>0&&kg.collected>0&&kg.level>1&&kg.alive_enemies==180);
 for(unsigned i=0;i<4000&&kg.frame<3600;i++)kit_demo_step();
 assert(kg.frame==3600&&kg.hp==kg.maxhp&&kg.scene==K_RUN);
 for(unsigned i=0;i<3600;i++)kit_showcase_tick(1400000,0,900000);
 assert(kit_showcase.done&&kit_showcase.frames==3600);
 unsigned frozen_frame=kg.frame;kit_demo_step();assert(kg.frame==frozen_frame);
 kg.invincible=0;kit_demo_step();assert(kg.invincible&&kg.frame==frozen_frame);
 printf("sprite storm and full-combat stationary max-build capture: PASS\n");
 return 0;
}
