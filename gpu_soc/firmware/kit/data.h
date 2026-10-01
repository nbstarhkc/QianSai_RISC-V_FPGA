/* Generated from Kit 1.7 by scripts/export_kit.py. See art/kit/LICENSE. */
#ifndef KIT_DATA_H
#define KIT_DATA_H
#include <stdint.h>
typedef struct {uint32_t offset;uint16_t w,h;uint8_t x,y,cw,ch;} KitSprite;
typedef struct {uint8_t kind;int16_t value;} KitUpgrade;
typedef struct {const char *name;uint16_t icon,sprite;uint8_t mix,amount,buff;int16_t damage,area;uint32_t velocity;uint16_t duration,cooldown;KitUpgrade upgrade[10];} KitAttack;
typedef struct {const char *name;uint16_t icon;uint8_t count;int16_t upgrade[5];} KitAttribute;
typedef struct {const char *name;uint16_t price,sprite,portrait;uint8_t skill;} KitPlayer;
typedef struct {const char *name;uint16_t sprite,hp,speed,damage,cooldown,range,magic_sprite,magic_speed;uint8_t kind,boss,drop;} KitEnemyDef;
typedef struct {uint8_t max_level;uint16_t cost[5];int16_t value[5];} KitPower;
typedef struct {uint8_t enemy;uint16_t weight;} KitSpawnEntry;
typedef struct {int32_t time,value,in_slope,out_slope;} KitCurveKey;
typedef struct {uint32_t start,end,rate;uint16_t count,radius;uint8_t pattern,nentries,nkeys;KitSpawnEntry entries[4];KitCurveKey curve[4];} KitWave;
#define KA_MIGHT 0
#define KA_ARMOR 1
#define KA_HPMAX 2
#define KA_RECOVERY 3
#define KA_COOLDOWN 4
#define KA_AREA 5
#define KA_SKILLSPEED 6
#define KA_DURATION 7
#define KA_AMOUNT 8
#define KA_MOVESPEED 9
#define KA_MAGNET 10
#define KA_GROWTH 11
#define KA_GREED 12
#define KA_CURSE 13
#define KS_BOTHSIDE 0
#define KS_BOUNCING 1
#define KS_CHAIN 2
#define KS_CIRCULARATTACK 3
#define KS_CIRCULARMOTION 4
#define KS_FOURCORNER 5
#define KS_INSIDESCOPE 6
#define KS_RANDOM 7
#define KS_TONEAREST 8
#define KIT_SPRITES 71
extern const KitSprite kit_sprites[71];
#define KIT_ATTACKS 9
extern const KitAttack kit_attacks[9];
#define KIT_ATTRIBUTES 14
extern const KitAttribute kit_attributes[14];
#define KIT_PLAYERS 3
extern const KitPlayer kit_players[3];
#define KIT_ENEMIES 28
extern const KitEnemyDef kit_enemy_defs[28];
#define KIT_WAVES 31
extern const KitWave kit_waves[31];
#define KIT_TILE_BYTES 581376u
extern const uint32_t kit_mirror_offsets[KIT_SPRITES];
#define KIT_ATLAS_BYTES 404224u
#define KIT_MAP_W 3200
#define KIT_MAP_H 3200
extern const KitPower kit_powers[14];
extern const uint32_t kit_atlas[];
extern const uint16_t kit_terrain[6][2];
extern const uint16_t kit_pickup_sprites[8];
#endif
