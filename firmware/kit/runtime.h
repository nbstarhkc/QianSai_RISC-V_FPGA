/* Portable fixed-step Kit simulation: no MMIO, allocator, floating point or OS. */
#ifndef KIT_RUNTIME_H
#define KIT_RUNTIME_H
#include "data.h"
#define KE_MAX 512
#define KIT_GAMEPLAY_ENEMY_CAP 384u
#define KIT_STRESS_TARGET 500u
/* Player weapons and enemy spells share the rendering/data structures, but use
   separate slot ranges.  A heavy enemy barrage must not starve active weapons. */
#define KP_PLAYER_MAX 192
#define KP_ENEMY_MAX 64
#define KP_MAX (KP_PLAYER_MAX+KP_ENEMY_MAX)
#define KD_MAX 512
#define KFX_MAX 48
#define KPROP_MAX 20
#define K_MONEY 23
#define KQ 256
#define KVIEW_W 640
#define KVIEW_H 360
#define KPLAY_TOP 40
#define KPLAY_BOTTOM (KVIEW_H-36)
#define K_GROWTH_FRAMES (30u*60u)
#define K_CHEST_KILLS 100u
#define K_CHEST_PITY_FRAMES (45u*60u)
#define K_SUPPLY_KILLS 35u
#define K_PROP_FRAMES (8u*60u)
#ifdef KIT_HOST
#define KDDR
#else
#define KDDR __attribute__((section(".ddr_bss")))
#endif
enum {K_MAIN,K_CHARACTER,K_STAGE,K_POWER,K_RUN,K_DRAFT,K_CHEST,K_PAUSE,K_DEAD,K_WIN,K_QUIT};
typedef struct {
 int32_t x,y;int16_t vx,vy;uint16_t age,cd;
 uint8_t burn,slow,freeze,hit;
 /* Scratch link for the visible-enemy grid. It is rebuilt before collision
    work and has no meaning outside that interval. */
 int16_t next;uint8_t alive,type;
} KEnemy;
_Static_assert(sizeof(KEnemy)==24,"Enemy state must remain 24 bytes");
typedef struct {
 int32_t x,y;uint32_t damage;int16_t vx,vy,target;uint16_t life,age,radius,angle,speed,sprite;
 uint8_t alive,skill,hops,buff,evolved;uint16_t visual_scale;
 /* One contiguous segment in this frame's contact arena. The segment stores
    enemy-slot generations, so recycling a slot cannot suppress a hit. */
 uint32_t contact_start;uint16_t contact_count;
} KProjectile;
typedef struct {int32_t x,y;uint32_t value;uint8_t alive,type,pull;} KDrop;
typedef struct {int32_t x,y;uint16_t life,sprite;uint32_t value;} KEffect;
typedef struct {int32_t x,y;uint8_t alive,fade;} KProp;
typedef struct {uint32_t gold;uint8_t unlocked,level[14];} KSave;
typedef struct {
 uint32_t frame,random,kills,gold,xp,xp_need,saturation,spawned;
 int32_t x,y,cam_x,cam_y;int16_t hp,maxhp,attribute[14];
 uint16_t cooldown[9];uint8_t active_level[9],passive_level[14],evolved[9];
 uint8_t scene,selection,character,stage,keys,facing,invincible,autopilot;
 /* Analogue stick in Q8 screen space (x right, y down, magnitude <= KQ).
   Non-zero means the player is driving with the stick, so movement uses the
   full 360-degree vector instead of the 8-way key mask. */
 int16_t analog_x,analog_y;
 uint8_t offers[5],offer_count,return_scene,player_hit;uint16_t notice_timer;
 const char *notice;uint32_t wave_budget[KIT_WAVES];uint16_t wave_pending[KIT_WAVES];
 uint8_t wave_started[KIT_WAVES];uint32_t level,alive_enemies,alive_shots,alive_drops;
 uint32_t enemy_tier,endless_start,endless_pending,chest_kills,chest_frame,chests_spawned;
 uint32_t supplies_spawned,props_spawned,supply_kills;
} KState;
extern KState kg;
extern KSave ksave;
extern KEnemy kenemies[KE_MAX];
extern uint64_t kenemy_hp[KE_MAX];
extern uint16_t kenemy_active[KE_MAX],kenemy_active_pos[KE_MAX];
extern uint16_t kenemy_active_count;
extern KProjectile kprojectiles[KP_MAX];
extern KDrop kdrops[KD_MAX];
extern KEffect keffects[KFX_MAX];
extern KProp kprops[KPROP_MAX];
/* Per-stage cycle totals; the host clock is inert, the board adapter supplies
   CLINT time. Stages: visual/move, spawn, enemies, grid, casts, shots, drops, FX. */
extern uint32_t kit_cpu_cycles[8];
void kit_init(uint32_t seed);
void kit_start(uint8_t character,uint8_t stage);
void kit_stress_begin_showcase(unsigned target);
extern uint8_t kit_stress_active;
void kit_step(void);
void kit_input(char key);
void kit_set_keys(uint8_t mask);
void kit_set_analog(int16_t ax,int16_t ay);
int kit_upgrade(unsigned id);
void kit_open_draft(void);
void kit_open_chest(void);
void kit_collect(unsigned i);
int kit_spawn(unsigned type,int32_t x,int32_t y);
void kit_enemy_activate(unsigned i);
void kit_enemy_release(unsigned i);
int kit_in_view(int32_t x,int32_t y);
uint64_t kit_enemy_health(unsigned type,uint32_t frame);
uint32_t kit_enemy_damage(unsigned type,uint32_t frame);
void kit_damage_enemy(unsigned i,unsigned damage,unsigned buff);
void kit_damage_player(unsigned damage);
unsigned kit_owned(unsigned passive);
unsigned kit_offer_level(unsigned id);
const char *kit_offer_name(unsigned id);
uint16_t kit_offer_icon(unsigned id);
int32_t kit_curve(const KitWave *wave,int32_t t);
unsigned kit_nearest(int32_t x,int32_t y,unsigned exclude,unsigned max_distance);
unsigned kit_live_count(void);
unsigned kit_live_count_scan(void);   /* O(n) reference for checking the cached count */
#endif
