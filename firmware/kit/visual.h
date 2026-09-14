#ifndef KIT_VISUAL_H
#define KIT_VISUAL_H
#include "runtime.h"
#include "effects.h"
#define KDEATH_MAX 512
#define KTRAIL_POINTS 32
typedef struct {int32_t x,y;uint16_t phase;uint8_t life,type,flip;} KDeath;
typedef struct {int32_t x,y;uint32_t frame;} KTrailPoint;
typedef struct {KTrailPoint point[KTRAIL_POINTS];uint16_t scale;uint8_t count,head,skill,evolved;} KTrail;
extern KDeath kdeaths[KDEATH_MAX];
extern KTrail ktrails[KP_MAX];
extern uint16_t kenemy_phase[KE_MAX];
void kit_visual_reset(void);
void kit_visual_step(void);
void kit_visual_death(unsigned enemy);
void kit_visual_shot(unsigned shot);
void kit_visual_sample(unsigned shot);
uint32_t kit_hit_add(unsigned timer);
void kit_enemy_wobble(unsigned type,unsigned phase,int32_t *bob,int32_t *shear);
#endif
