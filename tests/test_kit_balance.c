#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/kit/visual.h"

static void fresh(void){
 kit_init(123);kit_start(0,0);kg.invincible=1;
 memset(kg.active_level,0,sizeof(kg.active_level));
 for(unsigned i=0;i<KIT_WAVES;i++)kg.wave_started[i]=1;
}
static uint64_t xp_on_ground(void){
 uint64_t total=0;for(unsigned i=0;i<KD_MAX;i++)if(kdrops[i].alive&&kdrops[i].type<2)total+=kdrops[i].value;
 return total;
}
static unsigned drops_of(unsigned type){
 unsigned n=0;for(unsigned i=0;i<KD_MAX;i++)n+=kdrops[i].alive&&kdrops[i].type==type;return n;
}
static void visibility(void){
 fresh();int32_t left=kg.cam_x*KQ,right=(kg.cam_x+KVIEW_W)*KQ;
 int32_t top=(kg.cam_y+KPLAY_TOP)*KQ,bottom=(kg.cam_y+KPLAY_BOTTOM)*KQ;
 assert(kit_in_view(left,top)&&kit_in_view(right-1,bottom-1));
 assert(!kit_in_view(left-1,top)&&!kit_in_view(right,top));
 assert(!kit_in_view(left,top-1)&&!kit_in_view(left,bottom));
 int e=kit_spawn(23,kg.x,top-8*KQ);uint64_t hp=kenemies[e].hp;
 kit_damage_enemy(e,50000,1);assert(kenemies[e].hp==hp&&!kenemies[e].burn&&!kg.kills&&!kg.alive_drops);
 assert(kit_nearest(kg.x,top,KE_MAX,100)==KE_MAX);
 kenemies[e].burn=6;kenemies[e].freeze=120;kit_step();assert(kenemies[e].hp==hp);
 kg.cam_y-=16;assert(kit_in_view(kenemies[e].x,kenemies[e].y));
 assert(kit_nearest(kg.x,top,KE_MAX,100)==(unsigned)e);
 kit_damage_enemy(e,1,1);assert(kenemies[e].hp==hp-1&&kenemies[e].burn);
 kit_damage_enemy(e,50000,0);assert(!kenemies[e].alive&&kg.kills==1&&kg.alive_drops==1);
 /* A large aura overlaps the border: only the inside enemy can take damage. */
 fresh();top=(kg.cam_y+KPLAY_TOP)*KQ;
 int inside=kit_spawn(23,kg.x,top+8*KQ),outside=kit_spawn(23,kg.x,top-8*KQ);
 kenemies[inside].freeze=kenemies[outside].freeze=120;
 KProjectile *p=&kprojectiles[0];p->alive=1;p->skill=KS_CIRCULARATTACK;p->life=10;
 p->x=kg.x;p->y=top;p->radius=32;p->damage=5;kg.alive_shots=1;
 kit_step();assert(kenemies[inside].hp==15&&kenemies[outside].hp==20);
 /* Random strikes also obey the camera, including enemies under the HUD. */
 fresh();top=(kg.cam_y+KPLAY_TOP)*KQ;outside=kit_spawn(23,kg.x,top-4*KQ);
 kenemies[outside].freeze=120;kg.active_level[KS_RANDOM]=11;kg.cooldown[KS_RANDOM]=0;
 kit_step();assert(kenemies[outside].hp==20&&kg.alive_shots==0);
}
static void loot(void){
 fresh();kg.chest_kills=K_CHEST_KILLS-1;
 for(unsigned i=0;i<KD_MAX;i++)kdrops[i]=(KDrop){kg.x+100*KQ,kg.y,40,1,0,0};
 kg.alive_drops=KD_MAX;uint64_t xp=xp_on_ground();
 int e=kit_spawn(23,kg.x+100*KQ,kg.y);kit_damage_enemy(e,50000,0);
 assert(kg.chests_spawned==1&&drops_of(3)==1&&kg.alive_drops==KD_MAX);
 assert(xp_on_ground()==xp+40&&kg.chest_kills==0);
 kg.supply_kills=K_SUPPLY_KILLS-1;xp=xp_on_ground();
 e=kit_spawn(23,kg.x+100*KQ,kg.y);kit_damage_enemy(e,50000,0);
 assert(kg.supplies_spawned==1&&kg.alive_drops==KD_MAX&&xp_on_ground()==xp+40);
 assert(drops_of(2)+drops_of(4)+drops_of(6)==1);
 /* Boss chest, timed pity and kill pity use one common successful-drop clock. */
 fresh();kg.frame=K_CHEST_PITY_FRAMES;kg.chest_kills=9;
 e=kit_spawn(23,kg.x+100*KQ,kg.y);kit_damage_enemy(e,50000,0);
 assert(kg.chests_spawned==1&&kg.chest_frame==kg.frame);
 e=kit_spawn(2,kg.x+100*KQ,kg.y);kit_damage_enemy(e,50000,0);
 assert(kg.chests_spawned==2&&kg.chest_kills==0);
 unsigned first=kg.props_spawned;assert(first>0);
 for(unsigned i=0;i<KPROP_MAX;i++)kprops[i].alive=kprops[i].fade=0;
 kg.frame=K_PROP_FRAMES-1;kg.enemy_tier=0;kit_step();
 assert(kg.props_spawned==first+1);
 for(unsigned i=0;i<KPROP_MAX;i++)if(kprops[i].alive)assert(kit_in_view(kprops[i].x,kprops[i].y));
}
static void global_growth(void){
 fresh();
 for(unsigned type=0;type<KIT_ENEMIES;type++){
  assert(kit_enemy_health(type,0)==kit_enemy_defs[type].hp);
  uint64_t a=kit_enemy_health(type,5*60*60),b=kit_enemy_health(type,10*60*60);
  assert(b>a&&a>kit_enemy_defs[type].hp);
  assert(kit_enemy_damage(type,10*60*60)>kit_enemy_damage(type,0));
  /* Existing offscreen and frozen enemies must grow with the visible ones. */
  int32_t x=type&1u?(kg.cam_x-100)*KQ:kg.x+80*KQ;
  int e=kit_spawn(type,x,kg.y);assert(e>=0);kenemies[e].hp--;kenemies[e].freeze=120;
 }
 kg.frame=K_GROWTH_FRAMES-1;kit_step();assert(kg.enemy_tier==1);
 for(unsigned i=0;i<KIT_ENEMIES;i++)assert(kenemies[i].hp==kit_enemy_health(i,kg.frame)-1);
 int fresh_enemy=kit_spawn(23,kg.x+80*KQ,kg.y);
 assert(kenemies[fresh_enemy].hp==kit_enemy_health(23,kg.frame));
 uint64_t long_run=kit_enemy_health(11,UINT32_MAX);
 assert(long_run>UINT32_MAX&&long_run>kit_enemy_health(11,UINT32_MAX-K_GROWTH_FRAMES));
 int cap=kg.maxhp;kg.frame=10*60*60-1;kit_step();assert(kg.maxhp==cap);
 /* Damage beyond 16-bit values cannot wrap into healing or tiny damage. */
 kg.invincible=0;kit_damage_player(UINT32_MAX);assert(kg.hp==0&&kg.scene==K_DEAD);
}
static void endless(void){
 fresh();assert(kg.endless_start==12u*60u*60u);
 kg.frame=kg.endless_start-1;kg.enemy_tier=kg.frame/K_GROWTH_FRAMES;
 kit_step();assert(kg.scene==K_RUN&&kg.alive_enemies==2&&kg.endless_pending==0);
 unsigned first=kg.spawned;
 for(unsigned i=0;i<60;i++)kit_step();
 assert(kg.scene==K_RUN&&kg.spawned>=first+8);
 /* Full capacity keeps pending endless spawns and emits them as slots open. */
 while(kg.alive_enemies<KE_MAX)assert(kit_spawn(23,kg.x+400*KQ,kg.y)>=0);
 for(unsigned i=0;i<30;i++)kit_step();
 assert(kg.endless_pending>=4);
 unsigned pending=kg.endless_pending;kenemies[0].alive=0;kg.alive_enemies--;
 kit_step();assert(kg.alive_enemies==KE_MAX&&kg.endless_pending==pending-1);
 assert(kg.scene!=K_WIN);
}
int main(void){visibility();loot();global_growth();endless();puts("Visible-only damage / guaranteed loot / global 64-bit growth / endless backlog PASS");}
