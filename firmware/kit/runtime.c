/* Kit 1.7 mechanics translated from the supplied MIT Unity project.
   Authoritative numeric tables are generated; coordinates are Q24.8 pixels,
   with 32 pixels per Unity world unit. Simulation advances exactly 60 Hz. */
#include "runtime.h"
#include "visual.h"
#include "math.h"
#include "../trig.h"
#ifdef KIT_PROFILE
#include <time.h>
#endif
#ifndef KIT_HOST
#include "../game.h"
#define KVEC(o) REG(IO_APB_SLAVE_0_INPUT+0x300u+(o))
#endif
#define KCOS(a) trig_cos[((unsigned)(a)>>1)&127u]
#define KSIN(a) trig_sin[((unsigned)(a)>>1)&127u]
#define KQ_SHIFT 8
KState kg;
KSave ksave KDDR;
/* Enemy records, hit points and the active index list are CPU-only. Keeping
   them in high DDR leaves the 12 KiB OCR region for code and frequently used
   bookkeeping. */
KEnemy kenemies[KE_MAX] KDDR;
uint64_t kenemy_hp[KE_MAX] KDDR;
/* Removal swaps the tail into the freed position, so every live enemy is
   visited once without scanning empty slots. */
uint16_t kenemy_active[KE_MAX] KDDR,kenemy_active_pos[KE_MAX] KDDR;
uint16_t kenemy_active_count;
static uint16_t enemy_slot_gen[KE_MAX] KDDR;
KProjectile kprojectiles[KP_MAX] KDDR;
KDrop kdrops[KD_MAX] KDDR;
KEffect keffects[KFX_MAX] KDDR;
KProp kprops[KPROP_MAX];
/* Keep the original world-aligned bin boundaries and traversal order, but
   store only bins intersecting the damage viewport. Offscreen enemies are
   excluded by the game rules, so clearing 2704 world bins each tick is wasted. */
#define GRID_W (KIT_MAP_W/64+2)
#define GRID_H (KIT_MAP_H/64+2)
#define VIEW_GRID_W (KVIEW_W/64+2)
#define VIEW_GRID_H ((KPLAY_BOTTOM-KPLAY_TOP)/64+2)
static int16_t grid[VIEW_GRID_W*VIEW_GRID_H];
static int16_t grid_x,grid_y;
static uint8_t visible_props[KPROP_MAX],visible_prop_count;
uint32_t kit_cpu_cycles[8] KDDR;
/* Diagnostics do not belong in the scarce OCR bookkeeping budget. */
uint32_t kit_probe_cycles[8] KDDR;
uint32_t vector_accel;
uint32_t kit_hit_calls KDDR,kit_hit_cells KDDR,kit_hit_checks KDDR;
/* The enemy definition table is in DDR. These small per-type values avoid
   reloading its larger records in every movement and collision pass. */
typedef struct {
 uint16_t move_speed,cooldown,magic_speed,magic_sprite;
 uint32_t range2,range_stop2;
 uint8_t kind,boss;
} EnemyBehavior;
static EnemyBehavior enemy_behavior[KIT_ENEMIES];
static uint16_t enemy_current_damage[KIT_ENEMIES] KDDR;
static uint64_t enemy_current_health[KIT_ENEMIES] KDDR;
static uint32_t enemy_cache_tier=UINT32_MAX;
static uint16_t enemy_free_cursor;
static uint16_t drop_free_cursor,drop_xp_cursor;
static uint8_t effect_cursor;
/* A projectile keeps a compact list of enemies touched in the previous step.
   The slot generation distinguishes a real repeat contact from a recycled
   enemy index, without paying for one full KE_MAX bitmap per projectile. */
typedef struct {uint16_t id,generation;} KContact;
#define KCONTACT_CAP (KP_PLAYER_MAX*KE_MAX)
static KContact contact_arena[2][KCONTACT_CAP] KDDR;
static KContact *contact_prev=contact_arena[0],*contact_cur=contact_arena[1];
static uint32_t contact_used;
static uint16_t contact_marker[KE_MAX] KDDR,contact_epoch;
uint8_t kit_stress_active;
static uint16_t stress_quota[KIT_ENEMIES] KDDR;
static uint32_t stress_sequence,stress_rng_state;
static uint16_t stress_target;
static void enemy_refresh_growth_cache(void);
static void active_reset(void){
 kenemy_active_count=0;
 for(unsigned i=0;i<KE_MAX;i++)kenemy_active_pos[i]=0xffffu;
}
static void active_remove(unsigned i){
 if(i>=KE_MAX)return;
 uint16_t p=kenemy_active_pos[i];
 if(p==0xffffu||p>=kenemy_active_count)return;
 uint16_t last=kenemy_active[--kenemy_active_count];
 kenemy_active[p]=last;
 kenemy_active_pos[last]=p;
 kenemy_active_pos[i]=0xffffu;
}
static void active_append(unsigned i){
 if(i>=KE_MAX||kenemy_active_count>=KE_MAX)return;
 kenemy_active_pos[i]=kenemy_active_count;
 kenemy_active[kenemy_active_count++]=(uint16_t)i;
}
/* Isqrt of immutable wave counts; recomputing all 31 every logic step was
   measurable in the siege profile and never changes during a run. */
static uint8_t wave_side[KIT_WAVES] KDDR;
#ifdef KIT_HOST
#ifdef KIT_PROFILE
static uint32_t profile_origin;
static uint32_t cpu_time(void){
 struct timespec ts;
 clock_gettime(CLOCK_MONOTONIC,&ts);
 uint64_t ns=(uint64_t)ts.tv_sec*1000000000ull+(uint32_t)ts.tv_nsec;
 uint32_t v=(uint32_t)(ns/10);
 if(!profile_origin)profile_origin=v;
 return v-profile_origin;
}
#else
static uint32_t cpu_time(void){return 0;}
#endif
#else
extern uint32_t tick(void);
static uint32_t cpu_time(void){return tick();}
#endif
static void cpu_stage(unsigned stage,uint32_t *last){uint32_t now=cpu_time();kit_cpu_cycles[stage]+=now-*last;*last=now;}
#ifdef KIT_PROFILE
static void probe(unsigned stage,uint32_t *last){uint32_t now=cpu_time();kit_probe_cycles[stage]+=now-*last;*last=now;}
#define KPROBE(stage,last) probe(stage,last)
#else
#define KPROBE(stage,last) ((void)(last))
#endif
static void zero(void *ptr,unsigned n){uint8_t *p=ptr;while(n--)*p++=0;}
static int32_t min32(int32_t a,int32_t b){return a<b?a:b;}
static int32_t max32(int32_t a,int32_t b){return a>b?a:b;}
static int32_t clamp(int32_t a,int32_t lo,int32_t hi){return min32(max32(a,lo),hi);}
static uint32_t random32(void){uint32_t x=kg.random;x^=x<<13;x^=x>>17;x^=x<<5;return kg.random=x;}
static uint32_t random_n(uint32_t n){return n?random32()%n:0;}
static unsigned distance2(int32_t ax,int32_t ay,int32_t bx,int32_t by){
 /* C division truncates toward zero; use the exact same rule without the
    generic signed-division helper on RV32IM.  |ax-bx| stays below 2^31. */
 int32_t dx=ax-bx,dy=ay-by;
 int32_t x=dx>=0?dx>>KQ_SHIFT:-((-dx)>>KQ_SHIFT);
 int32_t y=dy>=0?dy>>KQ_SHIFT:-((-dy)>>KQ_SHIFT);
 return (unsigned)(x*x+y*y);
}
/* Only the projectile collision loop gets the always-inlined form.  Keeping it
   separate avoids duplicating distance2 at every other low-frequency caller. */
static inline __attribute__((always_inline)) unsigned collision_distance2(
 int32_t ax,int32_t ay,int32_t bx,int32_t by){
 int32_t dx=ax-bx,dy=ay-by;
 int32_t x=dx>=0?dx>>KQ_SHIFT:-((-dx)>>KQ_SHIFT);
 int32_t y=dy>=0?dy>>KQ_SHIFT:-((-dy)>>KQ_SHIFT);
 if(x>32767||x< -32767||y>32767||y< -32767)return UINT32_MAX;
 return (unsigned)(x*x+y*y);
}
static void vector(int32_t dx,int32_t dy,int32_t speed,int16_t *vx,int16_t *vy){
 dx/=16;dy/=16;
 while(dx>32767||dx< -32767||dy>32767||dy< -32767){dx/=2;dy/=2;}
 if(!speed||(!dx&&!dy)){*vx=0;*vy=0;return;}
 if(vector_accel){
#ifndef KIT_HOST
  uint32_t v;
  KVEC(4)=((uint32_t)(uint16_t)dy<<16)|(uint16_t)dx;
  KVEC(0x0c)=speed;
  v=KVEC(0x14);
  *vx=(int16_t)(v&0xffffu);*vy=(int16_t)(v>>16);return;
#endif
 }
 unsigned n=kit_isqrt((unsigned)(dx*dx+dy*dy));
 if(!n){*vx=0;*vy=0;}else{*vx=(int16_t)(dx*speed/(int32_t)n);*vy=(int16_t)(dy*speed/(int32_t)n);}
}
static void camera(void){kg.cam_x=clamp(kg.x/KQ-KVIEW_W/2,0,KIT_MAP_W-KVIEW_W);kg.cam_y=clamp(kg.y/KQ-KVIEW_H/2,0,KIT_MAP_H-KVIEW_H);}
int kit_in_view(int32_t x,int32_t y){
 int32_t sx=x-kg.cam_x*KQ,sy=y-kg.cam_y*KQ;
 return sx>=0&&sx<KVIEW_W*KQ&&sy>=KPLAY_TOP*KQ&&sy<KPLAY_BOTTOM*KQ;
}
static uint64_t health_scale(uint32_t tier){return 100u+25ull*tier+5ull*tier*tier;}
uint64_t kit_enemy_health(unsigned type,uint32_t frame){
 if(type>=KIT_ENEMIES)return 0;
 return ((uint64_t)kit_enemy_defs[type].hp*health_scale(frame/K_GROWTH_FRAMES)+99u)/100u;
}
uint32_t kit_enemy_damage(unsigned type,uint32_t frame){
 if(type>=KIT_ENEMIES)return 0;
 return (uint32_t)(((uint64_t)kit_enemy_defs[type].damage*(100ull+8ull*(frame/K_GROWTH_FRAMES))+99u)/100u);
}
static void growth_step(void){
 uint32_t tier=kg.frame/K_GROWTH_FRAMES;if(tier==kg.enemy_tier)return;
 for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned i=kenemy_active[ai];
  unsigned type=kenemies[i].type;
  /* Preserve damage already dealt while raising the remaining maximum. */
  kenemy_hp[i]+=kit_enemy_health(type,kg.frame)-kit_enemy_health(type,kg.enemy_tier*K_GROWTH_FRAMES);
 }
 kg.enemy_tier=tier;
 enemy_refresh_growth_cache();
}
static void enemy_refresh_growth_cache(void){
 uint32_t tier=kg.frame/K_GROWTH_FRAMES;
 if(tier==enemy_cache_tier)return;
 enemy_cache_tier=tier;
 for(unsigned type=0;type<KIT_ENEMIES;type++){
  enemy_current_damage[type]=(uint16_t)kit_enemy_damage(type,kg.frame);
  enemy_current_health[type]=kit_enemy_health(type,kg.frame);
 }
}
static void notify(const char *s){kg.notice=s;kg.notice_timer=150;}
void kit_enemy_activate(unsigned i){
 if(i>=KE_MAX||kenemies[i].alive)return;
 kenemies[i].alive=1;
 enemy_slot_gen[i]++;
 if(!enemy_slot_gen[i])enemy_slot_gen[i]=1;
 active_append(i);
 kg.alive_enemies++;
}
__attribute__((section(".text.ddr"))) void kit_enemy_release(unsigned i){
 if(i>=KE_MAX)return;
 active_remove(i);
 kenemies[i].alive=0;
 if(i<enemy_free_cursor)enemy_free_cursor=(uint16_t)i;
}
static void effect(int32_t x,int32_t y,unsigned sprite,unsigned value){
 /* Damage text is cosmetic and short-lived; a ring prevents a slot scan per
    hit when a maxed weapon kills many enemies in the same step. */
 unsigned i=effect_cursor;effect_cursor=(uint8_t)((i+1)%KFX_MAX);
 keffects[i]=(KEffect){x,y,30,(uint16_t)sprite,value};
}
static unsigned drop_find_xp(unsigned start){
 if(!kg.alive_drops)return KD_MAX;
 for(unsigned n=0;n<KD_MAX;n++){
  unsigned i=(start+n)%KD_MAX;
  if(kdrops[i].alive&&kdrops[i].type<2)return i;
 }
 return KD_MAX;
}
static unsigned drop_new(unsigned type,int32_t x,int32_t y,unsigned value){
 unsigned slot=KD_MAX;
 if(kg.alive_drops<KD_MAX){
  for(unsigned n=0;n<KD_MAX;n++){
   unsigned i=(drop_free_cursor+n)%KD_MAX;
   if(!kdrops[i].alive){slot=i;break;}
  }
 }
 if(slot<KD_MAX){
  kdrops[slot]=(KDrop){x,y,value,1,(uint8_t)type,0};
  kg.alive_drops++;drop_free_cursor=(uint16_t)((slot+1)%KD_MAX);
  if(type<2)drop_xp_cursor=(uint16_t)((slot+1)%KD_MAX);
  return slot;
 }
 /* Saturation must not erase earned experience. Merge XP into a rotating
    record instead of searching all 512 entries for the nearest drop. */
 if(type<2){
  unsigned best=drop_find_xp(drop_xp_cursor);
  if(best<KD_MAX){
   kdrops[best].value+=value;
   drop_xp_cursor=(uint16_t)((best+1)%KD_MAX);
   return best;
  }
 }
 /* A chest or supply still needs an empty slot. Combine two XP records, then
    repurpose the first for the non-XP pickup. */
 if(type>=2){
  unsigned first=drop_find_xp(drop_xp_cursor),second=KD_MAX;
  if(first<KD_MAX)for(unsigned n=1;n<KD_MAX;n++){
   unsigned i=(first+n)%KD_MAX;
   if(kdrops[i].alive&&kdrops[i].type<2){second=i;break;}
  }
  if(first<KD_MAX&&second<KD_MAX){
   if(UINT32_MAX-kdrops[second].value<kdrops[first].value)return KD_MAX;
   kdrops[second].value+=kdrops[first].value;kdrops[second].type=1;
   kdrops[first]=(KDrop){x,y,value,1,(uint8_t)type,0};
   drop_xp_cursor=(uint16_t)((second+1)%KD_MAX);
   return first;
  }
 }
 kg.saturation++;
 return KD_MAX;
}
__attribute__((section(".text.ddr"))) unsigned kit_owned(unsigned passive){unsigned n=0;for(unsigned i=0;i<(passive?14u:9u);i++)n+=(passive?kg.passive_level[i]:kg.active_level[i])!=0;return n;}
__attribute__((section(".text.ddr"))) unsigned kit_offer_level(unsigned id){return id<9?kg.active_level[id]:id<23?kg.passive_level[id-9]:0;}
__attribute__((section(".text.ddr"))) const char *kit_offer_name(unsigned id){return id<9?kit_attacks[id].name:id<23?kit_attributes[id-9].name:"50 COINS";}
__attribute__((section(".text.ddr"))) uint16_t kit_offer_icon(unsigned id){return id<9?kit_attacks[id].icon:id<23?kit_attributes[id-9].icon:kit_pickup_sprites[6];}
__attribute__((section(".text.ddr"))) static int available(unsigned id,int owned){
 unsigned lv=kit_offer_level(id),cap=id<9?11u:kit_attributes[id-9].count;
 if(lv>=cap || (owned&&!lv))return 0;
 return lv || kit_owned(id>=9)<6;
}
__attribute__((section(".text.ddr"))) static void finish(unsigned scene){kg.scene=(uint8_t)scene;kg.keys=0;ksave.gold+=kg.gold;if(scene==K_MAIN)kit_stress_active=0;}
void kit_damage_player(unsigned damage){
 if(kg.scene!=K_RUN || kg.invincible)return;
 uint64_t scaled=(uint64_t)damage*(unsigned)max32(kg.attribute[KA_ARMOR],1)/100u;
 damage=(unsigned)(scaled>(unsigned)kg.hp?(unsigned)kg.hp:scaled);if(!damage)damage=1;
 kg.player_hit=12;kg.hp=(int16_t)max32(0,kg.hp-(int32_t)damage);
 if(!kg.hp)finish(K_DEAD);
}
void kit_damage_enemy(unsigned i,unsigned damage,unsigned buff){
 if(i>=KE_MAX || !kenemies[i].alive||!kit_in_view(kenemies[i].x,kenemies[i].y))return;
 KEnemy *e=&kenemies[i];e->hit=12;
 effect(e->x,e->y,0xffff,damage);
 if((uint64_t)damage>=kenemy_hp[i]){
  kit_visual_death(i);kit_enemy_release(i);kg.alive_enemies--;kg.kills++;
  unsigned drop=kit_enemy_defs[e->type].drop;
  unsigned placed=drop_new(drop,e->x,e->y,drop==0?40u:drop==1?80u:0u);
  kg.chest_kills++;kg.supply_kills++;
  if(drop==3&&placed<KD_MAX){kg.chests_spawned++;kg.chest_frame=kg.frame;kg.chest_kills=0;}
  else if(kg.chest_kills>=K_CHEST_KILLS || (kg.chest_kills>=10u&&kg.frame-kg.chest_frame>=K_CHEST_PITY_FRAMES)){
   if(drop_new(3,e->x,e->y,0)<KD_MAX){kg.chests_spawned++;kg.chest_frame=kg.frame;kg.chest_kills=0;}
  }
  if(kg.supply_kills>=K_SUPPLY_KILLS){
   unsigned roll=random_n(8),type=roll<4?2u:roll==4?4u:6u;
   if(drop_new(type,e->x,e->y,0)<KD_MAX){kg.supplies_spawned++;kg.supply_kills=0;}
  }
 }else{kenemy_hp[i]-=damage;if(buff==1)e->burn=186;else if(buff==2)e->slow=180;else if(buff==3)e->freeze=120;}
}
__attribute__((section(".text.ddr"))) int kit_upgrade(unsigned id){
 if(id==K_MONEY){kg.gold+=(50u*(unsigned)max32(1,kg.attribute[KA_GREED])+50u)/100u;return 1;}
 if(id>=23)return 0;
 if(kg.active_level[KS_CIRCULARMOTION])kg.cooldown[KS_CIRCULARMOTION]=1;
 if(id<9 && kg.active_level[id]==11 && !kg.evolved[id] && kg.passive_level[kit_attacks[id].mix]){
  kg.evolved[id]=1;notify("WEAPON EVOLVED");return 1;
 }
 if(!available(id,0))return 0;
 if(id<9){kg.active_level[id]++;kg.cooldown[id]=1;}
 else{
  unsigned a=id-9;int v=kit_attributes[a].upgrade[kg.passive_level[a]++];
  if(a==KA_HPMAX)kg.maxhp=(int16_t)(kg.maxhp+v);
  else kg.attribute[a]=(int16_t)(kg.attribute[a]+v);
 }
 return 1;
}
__attribute__((section(".text.ddr"))) void kit_open_draft(void){
 uint8_t pool[23];unsigned n=0;for(unsigned i=0;i<23;i++)if(available(i,0))pool[n++]=(uint8_t)i;
 if(!n){for(unsigned i=0;i<3;i++)kit_upgrade(K_MONEY);return;}
 kg.scene=K_DRAFT;kg.selection=0;kg.keys=0;kg.offer_count=3;
 for(unsigned i=0;i<3;i++){if(!n)kg.offers[i]=K_MONEY;else{unsigned k=random_n(n);kg.offers[i]=pool[k];pool[k]=pool[--n];}}
}
__attribute__((section(".text.ddr"))) void kit_open_chest(void){
 unsigned roll=random_n(6),n=roll>3?1:roll?3:5;kg.offer_count=(uint8_t)n;
 int real=0;
 for(unsigned i=0;i<9;i++)if(kg.active_level[i]==11&&!kg.evolved[i]&&kg.passive_level[kit_attacks[i].mix]){real=1;break;}
 if(!real)for(unsigned i=0;i<23;i++)if(available(i,1)){real=1;break;}
 if(!real){for(unsigned i=0;i<n;i++)kit_upgrade(K_MONEY);return;}
 kg.scene=K_CHEST;kg.selection=0;kg.keys=0;
 unsigned at=0;uint8_t chosen[23]={0};
 for(unsigned i=0;i<9&&at<n;i++)if(kg.active_level[i]==11&&!kg.evolved[i]&&kg.passive_level[kit_attacks[i].mix]){kg.offers[at++]=(uint8_t)i;chosen[i]=1;}
 while(at<n){uint8_t pool[23];unsigned count=0;for(unsigned i=0;i<23;i++){
   unsigned cap=i<9?11u:kit_attributes[i-9].count;
   if(available(i,1)&&kit_offer_level(i)+chosen[i]<cap)pool[count++]=(uint8_t)i;
  }
  unsigned id=count?pool[random_n(count)]:K_MONEY;kg.offers[at++]=(uint8_t)id;if(id<23)chosen[id]++;
 }
}
void kit_collect(unsigned i){
 if(i>=KD_MAX||!kdrops[i].alive)return;
 KDrop d=kdrops[i];kdrops[i].alive=0;kg.alive_drops--;
 if(d.type<2){kg.xp+=(d.value*(unsigned)kg.attribute[KA_GROWTH]+50u)/100u;}
 else if(d.type==2)kg.hp=(int16_t)min32(kg.maxhp,kg.hp+20);
 else if(d.type==3)kit_open_chest();
 else if(d.type==4){for(unsigned j=0;j<KD_MAX;j++)if(kdrops[j].alive&&kdrops[j].type<2)kdrops[j].pull=1;}
 else kg.gold+=(50u*(unsigned)max32(1,kg.attribute[KA_GREED])+50u)/100u;
}
int kit_spawn(unsigned type,int32_t x,int32_t y){
 if(type>=KIT_ENEMIES)return -1;
 enemy_refresh_growth_cache();
 unsigned i=enemy_free_cursor;
 for(;i<KE_MAX;i++)if(!kenemies[i].alive)break;
 if(i>=KE_MAX)for(i=0;i<enemy_free_cursor;i++)if(!kenemies[i].alive)break;
 for(;i<KE_MAX;i++)if(!kenemies[i].alive){
  KEnemy *e=&kenemies[i];zero(e,sizeof(*e));e->x=x;e->y=y;e->next=-1;e->type=(uint8_t)type;
  kenemy_hp[i]=enemy_current_health[type];kenemy_phase[i]=0;kenemy_facing[i]=(x>kg.x);kg.spawned++;
  kit_enemy_activate(i);
  enemy_free_cursor=(uint16_t)(i+1);
  while(enemy_free_cursor<KE_MAX&&kenemies[enemy_free_cursor].alive)enemy_free_cursor++;
  return (int)i;
 }
 kg.saturation++;return -1;
}
static uint32_t stress_rand(void){
 uint32_t s=stress_rng_state;
 s^=s<<13;s^=s>>17;s^=s<<5;
 stress_rng_state=s;
 return s;
}
static void stress_place_edge(uint32_t slot,int32_t *x,int32_t *y){
 int32_t left=(kg.cam_x+2)*KQ,right=(kg.cam_x+KVIEW_W-34)*KQ;
 int32_t top=(kg.cam_y+KPLAY_TOP+2)*KQ,bottom=(kg.cam_y+KPLAY_BOTTOM-34)*KQ;
 int32_t spanx=right-left,spany=bottom-top;
 int32_t jx=(int32_t)(stress_rand()&15u)-8;
 int32_t jy=(int32_t)(stress_rand()&15u)-8;
 switch(slot&3u){
  case 0:*x=left;*y=top+(int32_t)(stress_rand()%(unsigned)(spany/KQ+1))*KQ+jy*KQ;break;
  case 1:*x=right;*y=top+(int32_t)(stress_rand()%(unsigned)(spany/KQ+1))*KQ+jy*KQ;break;
  case 2:*x=left+(int32_t)(stress_rand()%(unsigned)(spanx/KQ+1))*KQ+jx*KQ;*y=top;break;
  default:*x=left+(int32_t)(stress_rand()%(unsigned)(spanx/KQ+1))*KQ+jx*KQ;*y=bottom;break;
 }
 *x=clamp(*x,left,right);
 *y=clamp(*y,top,bottom);
}
/* The display uses the ordinary wave table as its population mix. Continuous
   waves contribute their rate and duration; scripted waves contribute count.
   Every enemy type receives one slot before the remaining slots are apportioned. */
static void stress_make_quotas(unsigned target){
 uint32_t weights[KIT_ENEMIES]={0},remainders[KIT_ENEMIES]={0},total=0;
 for(unsigned i=0;i<KIT_WAVES;i++){
  const KitWave *w=&kit_waves[i];uint64_t budget;
  if(w->pattern)budget=(uint64_t)w->count*65536u;
  else{
   uint64_t integral=0;
   for(unsigned j=0;j<32;j++){
    int32_t c=kit_curve(w,(int32_t)(j*2048u+1024u));
    if(c>0)integral+=(unsigned)c;
   }
   budget=(uint64_t)w->rate*(w->end-w->start)*integral/(32ull*65536u);
  }
  unsigned sum=0;
  for(unsigned j=0;j<w->nentries;j++)sum+=w->entries[j].weight;
  if(!sum)continue;
  for(unsigned j=0;j<w->nentries;j++)
   weights[w->entries[j].enemy]+=(uint32_t)(budget*w->entries[j].weight/sum/256u);
 }
 for(unsigned t=0;t<KIT_ENEMIES;t++)total+=weights[t];
 unsigned remaining=target-KIT_ENEMIES,used=KIT_ENEMIES;
 for(unsigned t=0;t<KIT_ENEMIES;t++){
  uint64_t n=(uint64_t)remaining*weights[t];
  stress_quota[t]=(uint16_t)(1u+(total?n/total:remaining/KIT_ENEMIES));
  remainders[t]=total?(uint32_t)(n%total):0;
  used+=stress_quota[t]-1u;
 }
 while(used<target){
  unsigned best=0;
  for(unsigned t=1;t<KIT_ENEMIES;t++)if(remainders[t]>remainders[best])best=t;
  stress_quota[best]++;remainders[best]=0;used++;
 }
}
static void stress_refill(void){
 unsigned target=stress_target;
 if(target>KE_MAX)target=KE_MAX;
 if(kg.alive_enemies>=target)return;
 uint16_t counts[KIT_ENEMIES]={0};
 for(unsigned ai=0;ai<kenemy_active_count;ai++)
  counts[kenemies[kenemy_active[ai]].type]++;
 for(unsigned t=0;t<KIT_ENEMIES&&kg.alive_enemies<target;t++)
  while(counts[t]<stress_quota[t]&&kg.alive_enemies<target){
   int32_t x,y;
   stress_place_edge(stress_sequence++,&x,&y);
   if(kit_spawn(t,x,y)<0)return;
   counts[t]++;
  }
 /* A guard against any transient quota mismatch: fill the remaining slots
    without allowing the population to exceed the requested count. */
 while(kg.alive_enemies<target){
  int32_t x,y;
  unsigned slot=stress_sequence++;
  stress_place_edge(slot,&x,&y);
  if(kit_spawn(slot%KIT_ENEMIES,x,y)<0)break;
 }
}
static void stress_max_build(void){
 for(unsigned i=0;i<9;i++){kg.active_level[i]=11;kg.evolved[i]=1;}
 kg.character=2;kg.level=99;kg.xp=0;kg.xp_need=0x7fffffffu;kg.maxhp=100;
 for(unsigned i=0;i<14;i++)kg.attribute[i]=(int16_t)((i==KA_RECOVERY||i==KA_AMOUNT)?0:100);
 for(unsigned i=0;i<14;i++){
  kg.passive_level[i]=kit_attributes[i].count;
  int v=0;
  /* Permanent progression and the in-run passive track are separate. Apply
     both so every displayed level, stat and reward-pool decision agrees. */
  for(unsigned l=0;l<kit_powers[i].max_level;l++)v+=kit_powers[i].value[l];
  for(unsigned l=0;l<kit_attributes[i].count;l++)v+=kit_attributes[i].upgrade[l];
  if(i==KA_HPMAX)kg.maxhp=(int16_t)(kg.maxhp+v);
  else kg.attribute[i]=(int16_t)(kg.attribute[i]+v);
 }
 kg.hp=kg.maxhp;kg.invincible=1;kg.autopilot=0;
}
void kit_stress_begin_showcase(unsigned target){
 if(target<KIT_ENEMIES)target=KIT_ENEMIES;
 if(target>KE_MAX)target=KE_MAX;
 kit_start(2,0);
 stress_max_build();
 stress_target=(uint16_t)target;
 stress_make_quotas(target);
 stress_rng_state=0x9e3779b9u;stress_sequence=0;
 kit_stress_active=1;
 kg.scene=K_RUN;
 stress_refill();
}
unsigned kit_nearest(int32_t x,int32_t y,unsigned exclude,unsigned max_distance){
 unsigned best=KE_MAX,dist=max_distance*max_distance;
 for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned i=kenemy_active[ai];
  if(i!=exclude&&kit_in_view(kenemies[i].x,kenemies[i].y)){
   unsigned d=distance2(x,y,kenemies[i].x,kenemies[i].y);
   if(d<dist){dist=d;best=i;}
  }
 }
 return best;
}
/* Cubic Hermite evaluation matches Unity's unweighted AnimationCurve keys. */
__attribute__((section(".text.ddr"))) int32_t kit_curve(const KitWave *w,int32_t t){
 if(t<=w->curve[0].time)return w->curve[0].value;
 for(unsigned k=1;k<w->nkeys;k++)if(t<w->curve[k].time){
  const KitCurveKey *a=&w->curve[k-1],*b=&w->curve[k];int32_t dt=b->time-a->time;
  if(dt<=0)return b->value;
  int32_t u=(int32_t)(((int64_t)(t-a->time)*65536)/dt);
  int32_t u2=(int32_t)((int64_t)u*u/65536),u3=(int32_t)((int64_t)u2*u/65536);
  int32_t h0=2*u3-3*u2+65536,h1=u3-2*u2+u,h2=-2*u3+3*u2,h3=u3-u2;
  int64_t v=(int64_t)h0*a->value+(int64_t)h2*b->value;
  v+=(int64_t)h1*((int64_t)dt*a->out_slope/65536)+(int64_t)h3*((int64_t)dt*b->in_slope/65536);
  return max32(0,(int32_t)(v/65536));
 }
 return w->curve[w->nkeys-1].value;
}
static unsigned wave_enemy(const KitWave *w){unsigned total=0;for(unsigned k=0;k<w->nentries;k++)total+=w->entries[k].weight;
 unsigned r=random_n(total);for(unsigned k=0;k<w->nentries;k++){if(r<w->entries[k].weight)return w->entries[k].enemy;r-=w->entries[k].weight;}return w->entries[0].enemy;}
static void spawn_waves(void){
 for(unsigned i=0;i<KIT_WAVES;i++){
  const KitWave *w=&kit_waves[i];if(kg.frame<w->start)continue;
  if(!kg.wave_started[i]){kg.wave_started[i]=1;if(w->pattern)kg.wave_pending[i]=w->count;}
  if(!w->pattern&&kg.frame<w->end){
   int32_t t=(int32_t)(((uint64_t)(kg.frame-w->start)*65536)/(w->end-w->start));
   uint32_t add=(uint32_t)((uint64_t)w->rate*(unsigned)kit_curve(w,t)/65536u);
   kg.wave_budget[i]+=add*(unsigned)kg.attribute[KA_CURSE]/100u;
   while(kg.wave_budget[i]>=65536u){kg.wave_budget[i]-=65536u;if(kg.wave_pending[i]<65535u)kg.wave_pending[i]++;}
  }
  /* Retain a capped wave's pending enemies; load never silently deletes content. */
  unsigned group=kg.wave_pending[i],angle=random_n(256),side=wave_side[i];
  int32_t cx=kg.x+(int32_t)KCOS(angle)*512,cy=kg.y+(int32_t)KSIN(angle)*512;
  while(kg.wave_pending[i]&&kg.alive_enemies<KIT_GAMEPLAY_ENEMY_CAP){
   int32_t x,y;unsigned n=group-kg.wave_pending[i];
   if(w->pattern==1){unsigned a=n*256u/max32(1,group);x=kg.x+KCOS(a)*w->radius;y=kg.y+KSIN(a)*w->radius;}
   else if(w->pattern==2){x=cx+((int32_t)(n%side)-(int32_t)side/2)*10*KQ;y=cy+((int32_t)(n/side)-(int32_t)side/2)*10*KQ;}
   else{unsigned a=random_n(256),r=448+random_n(65);x=kg.x+KCOS(a)*(int32_t)r;y=kg.y+KSIN(a)*(int32_t)r;}
   if(kit_spawn(wave_enemy(w),x,y)<0)break;
   kg.wave_pending[i]--;
  }
 }
}
static void spawn_endless(void){
 if(kg.frame<kg.endless_start)return;
 /* Eight enemies per game second, carrying backlog across a full pool. */
 if((kg.frame-kg.endless_start)%15u==0&&kg.endless_pending<=UINT32_MAX-2u)kg.endless_pending+=2;
 static const uint8_t types[]={4,9,13,16,18,22,24,26,27};
 while(kg.endless_pending&&kg.alive_enemies<KIT_GAMEPLAY_ENEMY_CAP){
  unsigned a=random_n(256),type=types[random_n(sizeof(types))];
  if(kit_spawn(type,kg.x+KCOS(a)*448,kg.y+KSIN(a)*448)<0)break;
  kg.endless_pending--;
 }
}
static void replenish_prop(void){
 unsigned visible=0,slot=KPROP_MAX;
 for(unsigned i=0;i<KPROP_MAX;i++){
  if(kprops[i].alive&&kit_in_view(kprops[i].x,kprops[i].y))visible++;
  if(!kprops[i].alive&&!kprops[i].fade&&slot==KPROP_MAX)slot=i;
 }
 if(visible>=6)return;
 if(slot==KPROP_MAX)for(unsigned i=0;i<KPROP_MAX;i++)if(!kit_in_view(kprops[i].x,kprops[i].y)){slot=i;break;}
 if(slot==KPROP_MAX)return;
 for(unsigned tries=0;tries<12;tries++){
  int32_t x=(kg.cam_x+24+(int)random_n(KVIEW_W-48))*KQ;
  int32_t y=(kg.cam_y+KPLAY_TOP+24+(int)random_n(KPLAY_BOTTOM-KPLAY_TOP-48))*KQ;
  if(distance2(x,y,kg.x,kg.y)<72u*72u)continue;
  int overlap=0;for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive&&distance2(x,y,kprops[i].x,kprops[i].y)<40u*40u)overlap=1;
  if(overlap)continue;
  kprops[slot]=(KProp){x,y,1,0};kg.props_spawned++;break;
 }
}
typedef struct {uint32_t damage;int speed,life,cooldown,amount,area;} Attack;
static Attack attack_stats(unsigned id){
 const KitAttack *d=&kit_attacks[id];Attack a={d->damage,(int)d->velocity,d->duration,d->cooldown,d->amount,d->area};
 for(unsigned l=1;l<kg.active_level[id];l++){
  KitUpgrade u=d->upgrade[l-1];switch(u.kind){case 0:a.damage+=u.value;break;case 1:a.cooldown-=a.cooldown*u.value/100;break;
   case 2:a.amount+=u.value;break;case 3:a.speed+=a.speed*u.value/100;break;default:a.area+=u.value;break;}
 }
 if(kg.evolved[id])switch(id){
  case KS_BOTHSIDE:a.cooldown=a.cooldown*3/10;a.area*=2;break;
  case KS_BOUNCING:a.speed=a.speed*3/2;a.amount+=3;break;
  case KS_CHAIN:case KS_RANDOM:a.cooldown=a.cooldown*3/10;break;
  case KS_CIRCULARMOTION:a.speed+=256;a.amount+=3;break;
  case KS_FOURCORNER:case KS_INSIDESCOPE:a.area*=2;break;
  case KS_TONEAREST:a.cooldown=9;a.damage=5;break;default:break;
 }
 a.damage=a.damage*kg.attribute[KA_MIGHT]/100+1;
 a.speed=a.speed*kg.attribute[KA_SKILLSPEED]/100;
 a.life=a.life*kg.attribute[KA_DURATION]/100;
 a.cooldown=max32(1,a.cooldown*kg.attribute[KA_COOLDOWN]/100);
 a.amount+=kg.attribute[KA_AMOUNT];a.area+=kg.attribute[KA_AREA];return a;
}
static int shot_new(unsigned skill,int32_t x,int32_t y,unsigned angle,const Attack *a){
 unsigned first=skill==9?KP_PLAYER_MAX:0,last=skill==9?KP_MAX:KP_PLAYER_MAX;
 for(unsigned i=first;i<last;i++)if(!kprojectiles[i].alive){
  KProjectile *p=&kprojectiles[i];zero(p,sizeof(*p));p->alive=1;p->x=x;p->y=y;p->skill=(uint8_t)skill;
  p->damage=a->damage;p->life=(uint16_t)max32(1,a->life);p->angle=(uint16_t)angle;p->target=-1;
  p->radius=(uint16_t)clamp(12*a->area/100,4,96);p->speed=(uint16_t)min32(32767,a->speed*32/60);
  p->vx=(int16_t)((int32_t)KCOS(angle)*p->speed/256);p->vy=(int16_t)((int32_t)KSIN(angle)*p->speed/256);
  p->visual_scale=(uint16_t)clamp(a->area*256/100,64,2048);p->evolved=skill<9?kg.evolved[skill]:0;
  p->buff=skill<9?kit_attacks[skill].buff:0;p->sprite=skill<9?kit_attacks[skill].sprite:0;kg.alive_shots++;kit_visual_shot(i);return (int)i;
 }
 kg.saturation++;return -1;
}
static void shot_die(KProjectile *p){if(p->alive){p->alive=0;kg.alive_shots--;}}
static void cast(unsigned id){
 Attack a=attack_stats(id);kg.cooldown[id]=(uint16_t)a.cooldown;
 unsigned amount=(unsigned)min32(a.amount,32);int n;
 if(id==KS_RANDOM){uint16_t targets[12];uint32_t distances[12];unsigned count=0;
  /* Retain nearest candidates with one squared-distance evaluation per enemy. */
  for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned e=kenemy_active[ai];if(kit_in_view(kenemies[e].x,kenemies[e].y)){
   uint32_t distance=distance2(kg.x,kg.y,kenemies[e].x,kenemies[e].y);
   if(distance>=224u*224u||(count==12&&distance>=distances[11]))continue;
   unsigned at=count;
   while(at&&distance<distances[at-1]){if(at<12){targets[at]=targets[at-1];distances[at]=distances[at-1];}at--;}
   if(at<12){targets[at]=(uint16_t)e;distances[at]=distance;}
   if(count<12)count++;
  }}
  while(amount--&&count){unsigned r=random_n(count),e=targets[r];targets[r]=targets[--count];a.life=30;int n=shot_new(id,kenemies[e].x,kenemies[e].y,0,&a);if(n>=0){kprojectiles[n].vx=0;kprojectiles[n].vy=0;}kit_damage_enemy(e,(unsigned)a.damage,kit_attacks[id].buff);}return;
 }
 if(id==KS_CIRCULARMOTION){
  /* One persistent ring. Recasts refresh its stats instead of overlapping
     independent rings with unrelated phases/lifetimes. */
  uint16_t slots[32];unsigned count=0,phase=0;
  for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive&&kprojectiles[i].skill==id){
   if(!count)phase=kprojectiles[i].angle;
   if(count<amount)slots[count++]=(uint16_t)i;else{shot_die(&kprojectiles[i]);ktrails[i].count=0;}
  }
  unsigned old_count=count;
  while(count<amount){
   n=shot_new(id,kg.x,kg.y,0,&a);if(n<0)break;slots[count++]=(uint16_t)n;
  }
  if(count<amount)kg.cooldown[id]=1;
  for(unsigned i=0;i<count;i++){
   KProjectile *p=&kprojectiles[slots[i]];unsigned angle=(phase+i*65536u/count)&65535u;
   unsigned scale=(unsigned)clamp(a.area*256/100,64,2048),radius=(unsigned)clamp(64*kg.attribute[KA_AREA]/100,24,160);
   unsigned changed=p->angle!=angle||i>=old_count||p->visual_scale!=scale||p->radius!=radius||p->evolved!=kg.evolved[id];
   p->angle=(uint16_t)angle;p->damage=a.damage;p->life=(uint16_t)(a.cooldown+1);
   p->speed=(uint16_t)(a.speed*256/360/60);p->radius=(uint16_t)radius;
   p->visual_scale=(uint16_t)scale;p->evolved=kg.evolved[id];
   p->x=kg.x+KSIN(angle>>8)*p->radius;p->y=kg.y+KCOS(angle>>8)*p->radius;p->vx=p->vy=0;
   if(changed)kit_visual_shot(slots[i]);
  }
  return;
 }
 if(id==KS_BOTHSIDE){a.life=60;shot_new(id,kg.x,kg.y,0,&a);shot_new(id,kg.x,kg.y,128,&a);return;}
 if(id==KS_FOURCORNER){a.life=60;unsigned step=kg.evolved[id]?32:64;for(unsigned ang=kg.evolved[id]?0u:32u;ang<256;ang+=step)shot_new(id,kg.x,kg.y,ang,&a);return;}
 if(id==KS_INSIDESCOPE){a.life=237;n=shot_new(id,kg.x,kg.y,0,&a);if(n>=0)kprojectiles[n].radius=(uint16_t)clamp(48*a.area/100,16,160);return;}
 if(id==KS_CIRCULARATTACK&&kg.evolved[id]){amount=16;a.area*=2;}
 for(unsigned i=0;i<amount;i++){
  unsigned angle=random_n(256),target=KE_MAX;
  if(id==KS_TONEAREST||id==KS_CHAIN){target=kit_nearest(kg.x,kg.y,KE_MAX,384);if(target==KE_MAX)continue;}
  if(id==KS_CIRCULARATTACK)angle=(kg.frame/60*32+i*256u/amount)&255u;
  if(id==KS_TONEAREST||id==KS_CHAIN)a.life=300;
  n=shot_new(id,kg.x,kg.y,angle,&a);if(n<0)break;
  KProjectile *p=&kprojectiles[n];
  if(target<KE_MAX){p->target=(int16_t)target;vector(kenemies[target].x-p->x,kenemies[target].y-p->y,p->speed,&p->vx,&p->vy);}

 }
}
static void grid_build(void){
 visible_prop_count=0;
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive&&kit_in_view(kprops[i].x,kprops[i].y))visible_props[visible_prop_count++]=(uint8_t)i;
 grid_x=kg.cam_x/64+1;grid_y=(kg.cam_y+KPLAY_TOP)/64+1;
 for(unsigned i=0;i<VIEW_GRID_W*VIEW_GRID_H;i++)grid[i]=-1;
 for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned i=kenemy_active[ai];if(kit_in_view(kenemies[i].x,kenemies[i].y)){int x=kenemies[i].x/(64*KQ)+1,y=kenemies[i].y/(64*KQ)+1;
  x-=grid_x;y-=grid_y;
  KEnemy *e=&kenemies[i];
  if(x>=0&&x<VIEW_GRID_W&&y>=0&&y<VIEW_GRID_H){unsigned b=(unsigned)(y*VIEW_GRID_W+x);e->next=grid[b];grid[b]=(int16_t)i;}else e->next=-1;
 }}
}
static void enemies_step(void){
 uint32_t pt=cpu_time(),pm=cpu_time();
 for(unsigned ai=0;ai<kenemy_active_count;){
  unsigned i=kenemy_active[ai];
  KEnemy *e=&kenemies[i];const EnemyBehavior *d=&enemy_behavior[e->type];e->age++;if(e->cd)e->cd--;if(e->hit)e->hit--;
   if(e->burn){if(e->burn%60u==6u)kit_damage_enemy(i,3,0);e->burn--;if(!e->alive)continue;}
  if(e->slow)e->slow--;
  if(e->freeze)e->freeze--;
   unsigned cached=d->move_speed;unsigned dist=distance2(e->x,e->y,kg.x,kg.y);
   int32_t speed=cached&0x7fffu;if(e->slow)speed/=2;if(e->freeze)speed=0;
  pm=cpu_time();
  if(d->kind==2){
    if(e->age<150)vector(kg.x-e->x,kg.y-e->y,speed,&e->vx,&e->vy);
   if(e->age>=480){e->alive=0;kit_enemy_release(i);kg.alive_enemies--;continue;}
  }else{
   if(dist>640u*640u&&e->age%300==0){unsigned a=random_n(256);e->x=kg.x+KCOS(a)*640;e->y=kg.y+KSIN(a)*640;}
    vector(kg.x-e->x,kg.y-e->y,speed,&e->vx,&e->vy);
   if(d->kind==1&&dist<d->range_stop2){e->vx=0;e->vy=0;}
  }
  KPROBE(4,&pm);
   if(!e->freeze){e->x+=e->vx;e->y+=e->vy;}
   if(!e->cd){
   if(d->kind==1&&dist<d->range2){
    Attack a={enemy_current_damage[e->type],d->magic_speed,300,0,1,60};int n=shot_new(9,e->x,e->y,0,&a);
    if(n>=0){kprojectiles[n].sprite=d->magic_sprite;vector(kg.x-e->x,kg.y-e->y,kprojectiles[n].speed,&kprojectiles[n].vx,&kprojectiles[n].vy);}
    e->cd=d->cooldown;
    }else if(d->kind!=1&&dist<24u*24u){kit_damage_player(enemy_current_damage[e->type]);e->cd=d->cooldown;}
   }
   ai++;
 }
 KPROBE(5,&pt);
}
static void hit_projectile(KProjectile *p){
 uint32_t pt=cpu_time(),pm=cpu_time(),pp=cpu_time();
 /* Skills trigger on entering an enemy, not once per frame spent overlapping. */
 unsigned r=p->skill==KS_CIRCULARMOTION?16u:p->radius;
 if(p->skill==KS_INSIDESCOPE&&p->age%60u!=1u)return;
 int px=p->x/KQ,py=p->y/KQ;
 int x0=clamp((px-(int)r-24)/64+1,0,GRID_W-1),x1=clamp((px+(int)r+24)/64+1,0,GRID_W-1);
 int y0=clamp((py-(int)r-24)/64+1,0,GRID_H-1),y1=clamp((py+(int)r+24)/64+1,0,GRID_H-1);
 x0=max32(x0-grid_x,0);x1=min32(x1-grid_x,VIEW_GRID_W-1);
 y0=max32(y0-grid_y,0);y1=min32(y1-grid_y,VIEW_GRID_H-1);
 unsigned use_inside=p->skill!=KS_INSIDESCOPE;
 uint32_t old_start=p->contact_start;unsigned old_count=p->contact_count;
 uint32_t new_start=contact_used;unsigned new_count=0;
 if(++contact_epoch==0){
  zero(contact_marker,sizeof(contact_marker));
  contact_epoch=1;
 }
 if(use_inside)for(unsigned n=0;n<old_count;n++){
  KContact c=contact_prev[old_start+n];
  if(c.id<KE_MAX&&c.generation==enemy_slot_gen[c.id])
   contact_marker[c.id]=contact_epoch;
 }
 if(use_inside&&x0<=x1&&y0<=y1){
  kit_hit_calls++;
  for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){kit_hit_cells++;
   for(int i=grid[y*VIEW_GRID_W+x];i>=0;i=kenemies[i].next)if(kenemies[i].alive){
    kit_hit_checks++;
    unsigned radius=r+(enemy_behavior[kenemies[i].type].boss?20u:12u);
    if(collision_distance2(p->x,p->y,kenemies[i].x,kenemies[i].y)>radius*radius)continue;
    unsigned entering=contact_marker[i]!=contact_epoch;
    if(contact_used<KCONTACT_CAP){
     contact_cur[contact_used++]=(KContact){(uint16_t)i,enemy_slot_gen[i]};
     new_count++;
    }
    if(entering){
     {uint32_t pd=cpu_time();kit_damage_enemy((unsigned)i,p->damage,p->buff);KPROBE(1,&pd);}
     if(p->skill==KS_TONEAREST){p->contact_start=new_start;p->contact_count=(uint16_t)new_count;shot_die(p);return;}
    }
   }
  }
 }else if(x0<=x1&&y0<=y1){
  kit_hit_calls++;
  for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){kit_hit_cells++;
   for(int i=grid[y*VIEW_GRID_W+x];i>=0;i=kenemies[i].next)if(kenemies[i].alive){
    kit_hit_checks++;
    unsigned radius=r+(enemy_behavior[kenemies[i].type].boss?20u:12u);
    if(collision_distance2(p->x,p->y,kenemies[i].x,kenemies[i].y)>radius*radius)continue;
    {uint32_t pd=cpu_time();kit_damage_enemy((unsigned)i,p->damage,p->buff);KPROBE(1,&pd);}
    if(p->skill==KS_TONEAREST){shot_die(p);return;}
   }
  }
 }
 KPROBE(0,&pt);
 p->contact_start=new_start;p->contact_count=(uint16_t)new_count;
 KPROBE(2,&pm);
 /* Destructible map props have the original equal ReplyHP/Suck/Purse weights. */
 pp=cpu_time();
 for(unsigned at=0;at<visible_prop_count;at++){unsigned i=visible_props[at];
 if(kprops[i].alive&&distance2(p->x,p->y,kprops[i].x,kprops[i].y)<(r+12)*(r+12)){
  kprops[i].alive=0;kprops[i].fade=21;unsigned n=random_n(3);if(drop_new(n==0?2u:n==1?4u:6u,kprops[i].x,kprops[i].y,0)<KD_MAX)kg.supplies_spawned++;
 }
 }
 KPROBE(3,&pp);
}
static void projectiles_step(void){
 uint32_t pm=cpu_time(),pv=cpu_time();contact_used=0;
 for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive){
  KProjectile *p=&kprojectiles[i];p->age++;if(p->skill!=KS_CIRCULARMOTION&&!p->life--){shot_die(p);continue;}
  if(p->skill==KS_CHAIN){
   if(p->target<0||!kenemies[p->target].alive||!kit_in_view(kenemies[p->target].x,kenemies[p->target].y)||distance2(p->x,p->y,kenemies[p->target].x,kenemies[p->target].y)<8u*8u){
    unsigned target=kit_nearest(p->x,p->y,(unsigned)p->target,256);
    if(target==KE_MAX||p->hops++>=3){shot_die(p);continue;}p->target=(int16_t)target;
   }
   vector(kenemies[p->target].x-p->x,kenemies[p->target].y-p->y,p->speed,&p->vx,&p->vy);
  }
  if(p->skill==KS_CIRCULARMOTION){p->angle=(uint16_t)(p->angle+p->speed);unsigned a=(p->angle>>8)&255u;
   p->x=kg.x+KSIN(a)*p->radius;p->y=kg.y+KCOS(a)*p->radius;
  }else if(p->skill==KS_INSIDESCOPE){p->x=kg.x;p->y=kg.y;}
  else{p->x+=p->vx;p->y+=p->vy;}
  if(p->skill==KS_BOUNCING){
   int32_t x0=(kg.cam_x+KVIEW_W/20)*KQ,x1=(kg.cam_x+KVIEW_W*19/20)*KQ;
   int32_t y0=(kg.cam_y+KVIEW_H/20)*KQ,y1=(kg.cam_y+KVIEW_H*19/20)*KQ;
   if((p->x<x0&&p->vx<0)||(p->x>x1&&p->vx>0)){p->vx=(int16_t)-p->vx;p->x=clamp(p->x,x0,x1);}
   if((p->y<y0&&p->vy<0)||(p->y>y1&&p->vy>0)){p->vy=(int16_t)-p->vy;p->y=clamp(p->y,y0,y1);}
  }
  pv=cpu_time();kit_visual_sample(i);
  KPROBE(6,&pv);
  if(p->skill==KS_RANDOM)continue;
  if(p->skill==9){if(distance2(p->x,p->y,kg.x,kg.y)<18u*18u){kit_damage_player(p->damage);shot_die(p);}continue;}
  pm=cpu_time();hit_projectile(p);
  KPROBE(7,&pm);
 }
 {KContact *tmp=contact_prev;contact_prev=contact_cur;contact_cur=tmp;}
 contact_used=0;
}
static void drops_step(void){
 unsigned magnet=(unsigned)kg.attribute[KA_MAGNET]*32u/100u;
 for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive){KDrop *d=&kdrops[i];unsigned dist=distance2(d->x,d->y,kg.x,kg.y);
  if(dist<magnet*magnet)d->pull=1;
  if(d->pull){int16_t vx,vy;vector(kg.x-d->x,kg.y-d->y,6*KQ,&vx,&vy);d->x+=vx;d->y+=vy;}
  if(dist<16u*16u){kit_collect(i);if(kg.scene!=K_RUN)return;}
 }
}
__attribute__((section(".text.ddr"))) void kit_start(uint8_t character,uint8_t stage){
 uint32_t seed=kg.random;uint8_t god=kg.invincible,auto_on=kg.autopilot;zero(&kg,sizeof(kg));
 kit_stress_active=0;
 zero(kenemies,sizeof(kenemies));zero(kenemy_hp,sizeof(kenemy_hp));
 zero(kprojectiles,sizeof(kprojectiles));zero(kdrops,sizeof(kdrops));zero(keffects,sizeof(keffects));
 drop_free_cursor=drop_xp_cursor=0;effect_cursor=0;
 kit_visual_reset();
 active_reset();enemy_free_cursor=0;
 contact_prev=contact_arena[0];contact_cur=contact_arena[1];
 contact_used=0;contact_epoch=0;zero(contact_marker,sizeof(contact_marker));
#ifndef KIT_HOST
 vector_accel=KVEC(0)==0x56454331u;
#else
 vector_accel=0;
#endif
 kg.random=seed?seed:0x17853921;kg.character=character%3;kg.stage=stage%2;kg.scene=K_RUN;kg.invincible=god;kg.autopilot=auto_on;
 for(unsigned type=0;type<KIT_ENEMIES;type++){
  const KitEnemyDef *d=&kit_enemy_defs[type];
  int32_t speed=d->speed*32*KQ/(20*60);
  enemy_behavior[type].move_speed=(uint16_t)(speed|(d->boss?0x8000u:0u));
  enemy_behavior[type].cooldown=(uint16_t)d->cooldown;
  enemy_behavior[type].magic_speed=(uint16_t)d->magic_speed;
  enemy_behavior[type].magic_sprite=(uint16_t)d->magic_sprite;
  enemy_behavior[type].range2=(unsigned)d->range*d->range;
  enemy_behavior[type].range_stop2=(unsigned)(d->range>16?d->range-16:0)*(unsigned)(d->range>16?d->range-16:0);
  enemy_behavior[type].kind=d->kind;
  enemy_behavior[type].boss=d->boss;
 }
 enemy_refresh_growth_cache();
 for(unsigned wave=0;wave<KIT_WAVES;wave++)wave_side[wave]=(uint8_t)(kit_isqrt(kit_waves[wave].count)+1);
 kg.x=KIT_MAP_W*KQ/2;kg.y=KIT_MAP_H*KQ/2;kg.level=1;kg.xp_need=100;kg.hp=100;kg.maxhp=100;
 for(unsigned a=0;a<14;a++)kg.attribute[a]=(int16_t)((a==KA_RECOVERY||a==KA_AMOUNT)?0:100);
 for(unsigned a=0;a<14;a++){int v=0;for(unsigned l=0;l<ksave.level[a];l++)v+=kit_powers[a].value[l];
  if(a==KA_HPMAX){kg.maxhp=(int16_t)(kg.maxhp+v);kg.hp=kg.maxhp;}else kg.attribute[a]=(int16_t)(kg.attribute[a]+v);}
 kit_upgrade(kit_players[kg.character].skill);
 zero(kprops,sizeof(kprops));camera();
 for(unsigned i=0;i<6;i++)replenish_prop();
 for(unsigned i=0;i<KIT_WAVES;i++){
  uint32_t end=kit_waves[i].pattern?kit_waves[i].start:kit_waves[i].end;
  if(end>kg.endless_start)kg.endless_start=end;
 }
}
__attribute__((section(".text.ddr"))) void kit_init(uint32_t seed){zero(&kg,sizeof(kg));zero(&ksave,sizeof(ksave));ksave.unlocked=1;ksave.gold=5000;kg.random=seed;kit_start(0,0);kg.scene=K_MAIN;}
void kit_set_keys(uint8_t mask){kg.keys=mask&15u;}
/* Analogue vector, Q8 screen space. Clamped to unit magnitude so a stick held
   into a corner cannot move faster than a stick pushed straight ahead. */
void kit_set_analog(int16_t ax,int16_t ay){
 int32_t x=ax,y=ay,mag=x*x+y*y;
 if(mag>(int32_t)KQ*KQ){unsigned d=kit_isqrt((unsigned)mag);
  if(d){x=x*KQ/(int32_t)d;y=y*KQ/(int32_t)d;}else{x=y=0;}}
 kg.analog_x=(int16_t)x;kg.analog_y=(int16_t)y;
}
void kit_step(void){
 if(kit_stress_active)kg.invincible=1;
 if(kg.notice_timer)kg.notice_timer--;
 if(kg.scene!=K_RUN)return;
 if(kg.xp>=kg.xp_need){
  if(kit_stress_active){kg.xp=0;kg.xp_need=0x7fffffffu;}
  else{kg.xp-=kg.xp_need;kg.level++;kg.xp_need+=50;kit_open_draft();return;}
 }
 uint32_t stamp=cpu_time();
 kit_visual_step();
 kg.frame++;int dx=((kg.keys&2u)!=0)-((kg.keys&1u)!=0),dy=((kg.keys&8u)!=0)-((kg.keys&4u)!=0);
 if(kg.autopilot){int32_t fx=0,fy=0;for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned e=kenemy_active[ai];
   int32_t rx=kg.x-kenemies[e].x,ry=kg.y-kenemies[e].y;
   /* Anything outside the signed-8.8 range is already outside the 128-unit
      influence radius; avoid a generic division for every far enemy. */
   if(rx>32767||rx< -32767||ry>32767||ry< -32767)continue;
   int32_t x=rx>=0?rx>>KQ_SHIFT:-((-rx)>>KQ_SHIFT),y=ry>=0?ry>>KQ_SHIFT:-((-ry)>>KQ_SHIFT);
   unsigned d=(unsigned)(x*x+y*y);if(d<128u*128u){fx+=x*4096/(int32_t)max32(1,(int)d);fy+=y*4096/(int32_t)max32(1,(int)d);}
  }
  dx=(fx>0)-(fx<0);dy=(fy>0)-(fy<0);
 }
 int32_t speed=kg.attribute[KA_MOVESPEED]*32*KQ/(20*60);
 int32_t mvx,mvy;
 if(kg.analog_x||kg.analog_y){
  /* 360-degree movement: the vector already carries both direction and
     magnitude, so no diagonal correction is needed. */
  mvx=(int32_t)kg.analog_x*speed/KQ;mvy=(int32_t)kg.analog_y*speed/KQ;
 }else{
  int32_t s=(dx&&dy)?speed*181/256:speed;
  mvx=dx*s;mvy=dy*s;
 }
 kg.x=clamp(kg.x+mvx,16*KQ,(KIT_MAP_W-16)*KQ);kg.y=clamp(kg.y+mvy,24*KQ,(KIT_MAP_H-24)*KQ);if(mvx)kg.facing=mvx<0;
 camera();
 if(kg.frame%60u==0)kg.hp=(int16_t)min32(kg.maxhp,kg.hp+kg.attribute[KA_RECOVERY]);
 cpu_stage(0,&stamp);
 growth_step();
 if(kit_stress_active)stress_refill();else{spawn_waves();spawn_endless();}
 if(!kit_stress_active&&kg.frame%K_PROP_FRAMES==0)replenish_prop();
 cpu_stage(1,&stamp);
 enemies_step();cpu_stage(2,&stamp);if(kg.scene!=K_RUN)return;
 grid_build();cpu_stage(3,&stamp);
 for(unsigned id=0;id<9;id++)if(kg.active_level[id]){if(kg.cooldown[id])kg.cooldown[id]--;if(!kg.cooldown[id])cast(id);}
 cpu_stage(4,&stamp);
 projectiles_step();cpu_stage(5,&stamp);if(kg.scene!=K_RUN)return;
 drops_step();cpu_stage(6,&stamp);
 for(unsigned i=0;i<KFX_MAX;i++)if(keffects[i].life){keffects[i].life--;keffects[i].y-=KQ/2;}
 /* Refill before rendering, so the displayed count includes replacements for
    enemies killed in this logic step. */
 if(kit_stress_active)stress_refill();
 cpu_stage(7,&stamp);
 /* Source waves flow into endless survival; only death or quitting ends a run. */
}
__attribute__((section(".text.ddr"))) void kit_input(char key){
 if(key>='A'&&key<='Z')key=(char)(key+'a'-'A');
 int prev=key=='a'||key=='w',next=key=='d'||key=='s',ok=key=='f'||key==' '||key=='\r',back=key=='q'||key==27;
 if(kg.scene==K_RUN){if(back){kg.scene=K_PAUSE;kg.keys=0;kg.selection=0;}return;}
 if(kg.scene==K_PAUSE){
  if(prev||next)kg.selection^=1;
  if(back||(ok&&!kg.selection))kg.scene=K_RUN;
  else if(ok){kg.scene=K_QUIT;kg.selection=0;}
  return;
 }
 if(kg.scene==K_QUIT){
  if(prev||next)kg.selection^=1;
  if(back||(ok&&!kg.selection)){kg.scene=K_PAUSE;kg.selection=0;}
  else if(ok){finish(K_MAIN);kg.gold=0;kg.selection=0;}
  return;
 }
 unsigned count=kg.scene==K_MAIN?4u:kg.scene==K_POWER?14u:kg.scene==K_STAGE?2u:3u;
 if(prev)kg.selection=(uint8_t)((kg.selection+count-1)%count);
 if(next)kg.selection=(uint8_t)((kg.selection+1)%count);
 /* A pending reward belongs to the current run. Back must not silently
    discard the run or bypass its level-up/chest choice. */
 if(back){
  if(kg.scene==K_DRAFT||kg.scene==K_CHEST)return;
  kit_stress_active=0;kg.scene=K_MAIN;kg.selection=0;return;
 }
 if(!ok)return;
 switch(kg.scene){
  case K_MAIN:
   if(kg.selection==3){kit_stress_begin_showcase(KIT_STRESS_TARGET);break;}
   kg.scene=kg.selection==0?K_CHARACTER:kg.selection==1?K_POWER:K_STAGE;kg.selection=0;break;
  case K_CHARACTER:
   if(!(ksave.unlocked&(1u<<kg.selection))){unsigned cost=kit_players[kg.selection].price;if(ksave.gold<cost){notify("NOT ENOUGH COINS");break;}ksave.gold-=cost;ksave.unlocked|=(uint8_t)(1u<<kg.selection);}
   kg.character=kg.selection;kg.scene=K_STAGE;kg.selection=0;break;
  case K_STAGE:kit_start(kg.character,kg.selection);break;
  case K_POWER:{unsigned a=kg.selection,lv=ksave.level[a],price=lv<kit_powers[a].max_level?kit_powers[a].cost[lv]:0;if(lv>=kit_powers[a].max_level){notify("MAX LEVEL");break;}if(ksave.gold<price){notify("NOT ENOUGH COINS");break;}ksave.gold-=price;ksave.level[a]++;notify("POWER UP PURCHASED");break;}
  case K_DRAFT:kit_upgrade(kg.offers[kg.selection]);kg.scene=K_RUN;kg.keys=0;break;
  case K_CHEST:for(unsigned i=0;i<kg.offer_count;i++)kit_upgrade(kg.offers[i]);kg.scene=K_RUN;kg.keys=0;break;
  case K_DEAD:case K_WIN:kit_stress_active=0;kg.scene=K_MAIN;kg.selection=0;break;
  default:break;
 }
}
/* Visible-element counters live here (not in render.c) so they stay with the
   runtime state used by kit_live_count. */
uint32_t kit_vis_enemies,kit_vis_shots,kit_vis_drops;
__attribute__((section(".text.ddr"))) unsigned kit_live_count(void){return 1u+kit_vis_enemies+kit_vis_shots+kit_vis_drops;}
/* Reference implementation: recount the active list and visible pools. The
   telemetry compares it with the cached count without paying that scan every
   rendered frame. */
__attribute__((section(".text.ddr"))) unsigned kit_live_count_scan(void){unsigned n=1;for(unsigned ai=0;ai<kenemy_active_count;ai++){unsigned e=kenemy_active[ai];int x=kenemies[e].x/KQ-kg.cam_x,y=kenemies[e].y/KQ-kg.cam_y;n+=(x>-48&&x<KVIEW_W+48&&y>-48&&y<KVIEW_H+48);}
 for(unsigned i=0;i<KP_MAX;i++)if(kprojectiles[i].alive){int x=kprojectiles[i].x/KQ-kg.cam_x,y=kprojectiles[i].y/KQ-kg.cam_y;n+=(x>-32&&x<KVIEW_W+32&&y>-32&&y<KVIEW_H+32);}
 for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive){int x=kdrops[i].x/KQ-kg.cam_x,y=kdrops[i].y/KQ-kg.cam_y;n+=(x>-24&&x<KVIEW_W+24&&y>-24&&y<KVIEW_H+24);}
 return n;
}
