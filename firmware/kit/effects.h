/* Generated effect sprite table; original source: art/kit/LICENSE. */
#ifndef KIT_EFFECTS_H
#define KIT_EFFECTS_H
#include <stdint.h>
typedef struct {uint32_t offset;uint16_t w,h;int32_t dw,dh,cx,cy;uint32_t crop;} KitVisualSprite;
typedef struct {uint16_t sprite;int16_t direction_offset;uint16_t trail_frames,trail_width;uint32_t trail_start,trail_end;} KitSkillVisual;
typedef struct {uint16_t death,shadow_sprite,amplitude;int16_t phase0,phase1;uint16_t rate,sx,sy;int16_t ox,oy;uint32_t shadow;} KitEnemyVisual;
extern const uint32_t kit_effect_pixels[];
extern const uint32_t kit_player_crops[48];
extern const uint16_t kit_player_shadows[3];
extern const KitVisualSprite kit_visual_sprites[];
extern const KitSkillVisual kit_skill_visuals[9];
extern const KitEnemyVisual kit_enemy_visuals[28];
#define KIT_PROP_BASE 543
#define KIT_PROP_SHADOW 545
#define KIT_PROP_DEATH 546
#define KIT_MAP_BRIGHTNESS 768u
#define KIT_SLOW_VISUAL 9
#define KIT_WHITE_VISUAL 10
#define KIT_EFFECT_BYTES 3153272u
#endif
