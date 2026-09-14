/* Immutable textures and independent visual state live in DDR. Effects cannot
   keep a killed enemy in collision bins or change game random-number sequences. */
#include "visual.h"
#include "../trig.h"
KDeath kdeaths[KDEATH_MAX] KDDR;
KTrail ktrails[KP_MAX] KDDR;
uint16_t kenemy_phase[KE_MAX] KDDR;
static unsigned death_cursor;
void kit_visual_reset(void){
 for(unsigned i=0;i<KDEATH_MAX;i++)kdeaths[i].life=0;
 for(unsigned i=0;i<KP_MAX;i++)ktrails[i].count=0;
 for(unsigned i=0;i<KE_MAX;i++)kenemy_phase[i]=0;
 death_cursor=0;
}
void kit_visual_death(unsigned i){
 KEnemy *e=&kenemies[i];unsigned slot=death_cursor;
 for(unsigned n=0;n<KDEATH_MAX;n++){slot=(death_cursor+n)%KDEATH_MAX;if(!kdeaths[slot].life)break;}
 kdeaths[slot]=(KDeath){e->x,e->y,kenemy_phase[i],18,e->type,e->vx<0};death_cursor=(slot+1)%KDEATH_MAX;
}
void kit_visual_shot(unsigned i){
 KTrail *t=&ktrails[i];KProjectile *p=&kprojectiles[i];t->count=0;t->head=0;t->skill=p->skill;t->evolved=p->evolved;t->scale=p->visual_scale;
 kit_visual_sample(i);
}
void kit_visual_sample(unsigned i){
 KTrail *t=&ktrails[i];KProjectile *p=&kprojectiles[i];if(p->skill>=9||!kit_skill_visuals[p->skill].trail_frames)return;
 t->point[t->head]=(KTrailPoint){p->x,p->y,kg.frame};t->head=(t->head+1)%KTRAIL_POINTS;if(t->count<KTRAIL_POINTS)t->count++;
}
__attribute__((section(".text.hot"))) void kit_visual_step(void){
 for(unsigned i=0;i<KDEATH_MAX;i++)if(kdeaths[i].life)kdeaths[i].life--;
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].fade)kprops[i].fade--;
 for(unsigned i=0;i<KE_MAX;i++)if(kenemies[i].alive&&!kenemies[i].freeze){unsigned rate=kit_enemy_visuals[kenemies[i].type].rate;if(kenemies[i].slow)rate/=2;kenemy_phase[i]=(uint16_t)(kenemy_phase[i]+rate);}
 if(kg.player_hit)kg.player_hit--;
}
uint32_t kit_hit_add(unsigned timer){
 if(!timer||timer>12)return 0;
 /* HitAnimationSo uses linear 0.1s in + 0.1s out. Alpha stays unchanged. */
 unsigned v=(timer>6?12-timer:timer)*255u/6u;return v*0x010101u;
}
__attribute__((section(".text.hot"))) void kit_enemy_wobble(unsigned type,unsigned phase,int32_t *bob,int32_t *shear){
 const KitEnemyVisual *e=&kit_enemy_visuals[type];unsigned w=kit_sprites[kit_enemy_defs[type].sprite].w;
 int32_t l=trig_sin[((phase+(unsigned)e->phase0)>>1)&127]*e->amplitude/256;
 int32_t r=trig_sin[((phase+(unsigned)e->phase1)>>1)&127]*e->amplitude/256;
 *bob=-(l+r)/2;*shear=-(r-l)/(int32_t)w;
}
