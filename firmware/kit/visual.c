/* Immutable textures and independent visual state live in DDR. Effects cannot
   keep a killed enemy in collision bins or change game random-number sequences. */
#include "visual.h"
#include "../trig.h"
#include "../affine.h"
KDeath kdeaths[KDEATH_MAX] KDDR;
KTrail ktrails[KP_PLAYER_MAX] KDDR;
uint16_t kenemy_phase[KE_MAX] KDDR;
uint8_t kenemy_facing[KE_MAX] KDDR;
static unsigned death_cursor;
/* Trail samples often reuse an unchanged velocity. Cache its exact table angle
   without changing point spacing, lifetime, shape or the projectile state. */
static struct {int16_t vx,vy;uint8_t angle,valid;} trail_direction[KP_PLAYER_MAX] KDDR;
void kit_visual_reset(void){
 for(unsigned i=0;i<KDEATH_MAX;i++)kdeaths[i].life=0;
 for(unsigned i=0;i<KP_PLAYER_MAX;i++){ktrails[i].count=0;trail_direction[i].valid=0;}
 for(unsigned i=0;i<KE_MAX;i++){kenemy_phase[i]=0;kenemy_facing[i]=0;}
 death_cursor=0;
}
void kit_visual_death(unsigned i){
 KEnemy *e=&kenemies[i];unsigned slot=death_cursor;
 for(unsigned n=0;n<KDEATH_MAX;n++){slot=(death_cursor+n)%KDEATH_MAX;if(!kdeaths[slot].life)break;}
 kdeaths[slot]=(KDeath){e->x,e->y,kenemy_phase[i],18,e->type,kenemy_facing[i]};death_cursor=(slot+1)%KDEATH_MAX;
}
void kit_visual_shot(unsigned i){
 if(i>=KP_PLAYER_MAX)return;
 trail_direction[i].valid=0;
 KTrail *t=&ktrails[i];KProjectile *p=&kprojectiles[i];t->count=0;t->head=0;t->skill=p->skill;t->evolved=p->evolved;t->scale=p->visual_scale;
 kit_visual_sample(i);
}
__attribute__((section(".text.hot"))) void kit_visual_sample(unsigned i){
 if(i>=KP_PLAYER_MAX)return;
 KTrail *t=&ktrails[i];KProjectile *p=&kprojectiles[i];if(p->skill>=9||!kit_skill_visuals[p->skill].trail_frames)return;
 unsigned angle;
 if(p->skill==KS_BOTHSIDE||p->skill==KS_TONEAREST){
  if(trail_direction[i].valid!=p->skill+1||trail_direction[i].vx!=p->vx||trail_direction[i].vy!=p->vy){
   trail_direction[i].vx=p->vx;trail_direction[i].vy=p->vy;
   trail_direction[i].angle=(uint8_t)kit_projectile_angle(p);trail_direction[i].valid=(uint8_t)(p->skill+1);
  }
  angle=trail_direction[i].angle;
 }else{trail_direction[i].valid=0;angle=kit_projectile_angle(p);}
 t->point[t->head]=(KTrailPoint){p->x,p->y,kg.frame,(uint16_t)angle};t->head=(t->head+1)%KTRAIL_POINTS;if(t->count<KTRAIL_POINTS)t->count++;
}
unsigned kit_trail_duration(unsigned skill){
 if(skill>=9)return 0;
 unsigned n=kit_skill_visuals[skill].trail_frames;return n>KTRAIL_MAX_AGE?KTRAIL_MAX_AGE:n;
}
uint32_t kit_trail_color(unsigned skill,unsigned evolved,unsigned age){
 unsigned duration=kit_trail_duration(skill);if(!duration||age>=duration)return 0;
 const KitSkillVisual *v=&kit_skill_visuals[skill];unsigned t=age*256/duration;
 uint32_t color=0;
 for(unsigned c=0;c<4;c++){
  unsigned from=(v->trail_start>>(c*8))&255u,to=(v->trail_end>>(c*8))&255u;
  color|=((from*(256-t)+to*t)/256)<<(c*8);
 }
 /* At most 34% opaque at the head, fade to zero; evolution changes RGB only. */
 unsigned alpha=(color>>24)*88u*(duration-age)/(255u*duration);
 return (alpha<<24)|((evolved&&skill==KS_CIRCULARMOTION)?0xffff00u:(color&0xffffffu));
}
unsigned kit_projectile_angle(const KProjectile *p){
 if(p->skill==KS_BOTHSIDE||p->skill==KS_TONEAREST)return (affine_angle(p->vx,p->vy)+(unsigned)kit_skill_visuals[p->skill].direction_offset)&255u;
 if(p->skill==KS_FOURCORNER)return (256u-p->angle)&255u;
 if(p->skill==KS_CIRCULARMOTION)return (256u-(p->angle>>8))&255u;
 return 0;
}
unsigned kit_trail_scale(unsigned skill,unsigned scale,unsigned age){
 unsigned duration=kit_trail_duration(skill);if(!duration||age>=duration)return 0;
 /* Full sprite silhouette at the head, progressively smaller behind it. */
 unsigned f=age*256/duration,f2=f*f/256,smooth=f2*(768-2*f)/256;
 return scale*(256-smooth)/256;
}
int32_t kit_trail_width(unsigned skill,unsigned scale,unsigned age){
 if(skill>=9)return 0;
 const KitVisualSprite *s=&kit_visual_sprites[kit_skill_visuals[skill].sprite];
 return (int32_t)((uint32_t)(s->dw<s->dh?s->dw:s->dh)*kit_trail_scale(skill,scale,age)/256u);
}
__attribute__((section(".text.hot"))) void kit_visual_step(void){
 for(unsigned i=0;i<KDEATH_MAX;i++)if(kdeaths[i].life)kdeaths[i].life--;
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].fade)kprops[i].fade--;
 for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned i=kenemy_active[ai];
  /* Keep the last meaningful facing when nearly stationary. */
  if(kenemies[i].vx< -16)kenemy_facing[i]=1;else if(kenemies[i].vx>16)kenemy_facing[i]=0;
  if(!kenemies[i].freeze){unsigned rate=kit_enemy_visuals[kenemies[i].type].rate;if(kenemies[i].slow)rate/=2;kenemy_phase[i]=(uint16_t)(kenemy_phase[i]+rate);}
 }
 if(kg.player_hit)kg.player_hit--;
}
uint32_t kit_hit_add(unsigned timer){
 if(!timer||timer>12)return 0;
 /* HitAnimationSo uses linear 0.1s in + 0.1s out. Alpha stays unchanged. */
 unsigned v=(timer>6?12-timer:timer)*255u/6u;return v*0x010101u;
}
__attribute__((section(".text.hot"))) void kit_enemy_wobble(unsigned type,unsigned phase,int32_t *bob,int32_t *shear){
 const KitEnemyVisual *e=&kit_enemy_visuals[type];
 /* Whole-sprite motion on the pixel grid: the old column-dependent shear
    moved different facial features across nearest-neighbour sample rows. */
 int32_t amplitude=e->amplitude/2;if(amplitude>KQ)amplitude=KQ;
 int32_t motion=trig_sin[(phase>>1)&127]*amplitude/256;
 *bob=((motion+KQ/2)>>8)*KQ;*shear=0;
}
