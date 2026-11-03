#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/kit/runtime.h"
static void invariants(void){
 unsigned e=0,p=0,d=0;for(unsigned i=0;i<KE_MAX;i++)e+=kenemies[i].alive!=0;
 for(unsigned i=0;i<KP_MAX;i++)p+=kprojectiles[i].alive!=0;
 for(unsigned i=0;i<KD_MAX;i++)d+=kdrops[i].alive!=0;
 assert(e==kg.alive_enemies);assert(p==kg.alive_shots);assert(d==kg.alive_drops);
 assert(kit_owned(0)<=6&&kit_owned(1)<=6);
 for(unsigned i=0;i<9;i++)assert(kg.active_level[i]<=11);
 for(unsigned i=0;i<14;i++)assert(kg.passive_level[i]<=kit_attributes[i].count);
 assert(kg.hp>=0&&kg.hp<=kg.maxhp);
}
static void fresh(void){kit_init(123);kit_start(1,0);}
static void progression(void){
 fresh();assert(kg.hp==100&&kg.xp_need==100&&kg.level==1);
 for(unsigned i=0;i<10;i++)assert(kit_upgrade(KS_BOTHSIDE));
 assert(kg.active_level[KS_BOTHSIDE]==11);assert(!kit_upgrade(KS_BOTHSIDE));
 assert(kit_upgrade(9+KA_ARMOR));assert(kg.attribute[KA_ARMOR]==90);
 kit_open_chest();assert(kg.offers[0]==KS_BOTHSIDE);kit_input('f');assert(kg.evolved[KS_BOTHSIDE]);assert(!kit_upgrade(KS_BOTHSIDE));
 for(unsigned i=0;i<9;i++)kit_upgrade(i);
 for(unsigned i=9;i<23;i++)kit_upgrade(i);
 assert(kit_owned(0)==6&&kit_owned(1)==6);
 for(unsigned j=0;j<20;j++)for(unsigned i=0;i<23;i++)kit_upgrade(i);
 unsigned gold=kg.gold;kit_open_draft();assert(kg.scene==K_RUN&&kg.gold==gold+150);invariants();
 gold=kg.gold;kit_open_chest();assert(kg.scene==K_RUN&&kg.gold>gold);invariants();
 kg.attribute[KA_GREED]=150;gold=kg.gold;kit_upgrade(K_MONEY);assert(kg.gold==gold+75);
 fresh();kg.xp=400;kit_step();assert(kg.scene==K_DRAFT&&kg.level==2&&kg.xp==300&&kg.xp_need==150);
 unsigned frame=kg.frame;for(unsigned i=0;i<300;i++)kit_step();assert(kg.frame==frame);
 kit_input('q');assert(kg.scene==K_DRAFT&&kg.frame==frame&&kg.xp==300);
 kit_input('f');kit_step();assert(kg.level==3&&kg.xp==150&&kg.xp_need==200);
 kit_input('f');kit_open_chest();unsigned rewards=kg.offer_count;
 kit_input('q');assert(kg.scene==K_CHEST&&kg.offer_count==rewards);
 kit_input('f');assert(kg.scene==K_RUN);
 kit_input('q');assert(kg.scene==K_PAUSE);kit_input('q');assert(kg.scene==K_RUN);
}
static void world_coordinates(void){
 fresh();for(unsigned i=0;i<KIT_WAVES;i++){kg.wave_started[i]=1;kg.wave_budget[i]=0;}
 int e=kit_spawn(23,kg.x+70*KQ,kg.y);assert(e>=0);kenemies[e].hp=30;
 for(unsigned i=0;i<30;i++)kit_step();
 assert(kenemies[e].hp<30||!kenemies[e].alive);
 assert(kg.x>640*KQ&&kg.y>360*KQ);invariants();
 fresh();kg.x=20*KQ;kg.y=25*KQ;kit_set_keys(5);for(unsigned i=0;i<100;i++)kit_step();assert(kg.x==16*KQ&&kg.y==24*KQ);
 kit_damage_player(1000);assert(kg.scene==K_DEAD&&kg.hp==0);unsigned frame=kg.frame;kit_step();assert(kg.frame==frame);
}
static void all_weapons(void){
 for(unsigned weapon=0;weapon<9;weapon++){
  fresh();kg.invincible=1;memset(kg.active_level,0,sizeof(kg.active_level));kg.active_level[weapon]=11;kg.evolved[weapon]=1;
  int e=kit_spawn(23,kg.x+50*KQ,kg.y);assert(e>=0);kenemies[e].hp=30000;
  for(unsigned i=0;i<240;i++){kit_step();if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');invariants();}
  int damaged=kenemies[e].hp<30000||!kenemies[e].alive;
  printf("weapon %u: damage=%d shots=%u\n",weapon,damaged,kg.alive_shots);assert(damaged);
 }
}
static void slot_partition(void){
 fresh();
 /* A full enemy-spell pool must not stop player weapons from casting. */
 for(unsigned i=KP_PLAYER_MAX;i<KP_MAX;i++){
  kprojectiles[i].alive=1;kprojectiles[i].skill=9;kprojectiles[i].life=10;
  kprojectiles[i].x=kg.x+100*KQ;kprojectiles[i].y=kg.y;kg.alive_shots++;
 }
 kg.active_level[KS_BOTHSIDE]=1;kg.cooldown[KS_BOTHSIDE]=0;
 kit_step();
 unsigned player=0,enemy=0;
 for(unsigned i=0;i<KP_MAX;i++){
  if(!kprojectiles[i].alive||kprojectiles[i].skill!=KS_BOTHSIDE)continue;
  if(i<KP_PLAYER_MAX)player++;else enemy++;
 }
 assert(player>=2&&enemy==0);invariants();
 /* Reverse check: full player pool must not block enemy spells in [KP_PLAYER_MAX,KP_MAX). */
 fresh();
 for(unsigned i=0;i<KP_PLAYER_MAX;i++){
  kprojectiles[i].alive=1;kprojectiles[i].skill=KS_BOTHSIDE;kprojectiles[i].life=10;
  kprojectiles[i].x=kg.x;kprojectiles[i].y=kg.y;kg.alive_shots++;
 }
 /* Spawn an enemy that casts skill 9 */
 int e=kit_spawn(4,kg.x+30*KQ,kg.y);assert(e>=0);
 kenemies[e].cd=0;kenemies[e].age=10;
 kit_step();
 unsigned enemy_casts=0;
 for(unsigned i=KP_PLAYER_MAX;i<KP_MAX;i++)if(kprojectiles[i].alive&&kprojectiles[i].skill==9)enemy_casts++;
 assert(enemy_casts>0);
}
static void enemy_cursor_regression(void){
 fresh();
 /* Fill slots 0..49 */
 int slots[50];
 for(unsigned i=0;i<50;i++){slots[i]=kit_spawn(0,kg.x+100*KQ,kg.y);assert(slots[i]==(int)i);}
 /* Release 27, 12, 5 in arbitrary order */
 kit_enemy_release(27);kenemies[27].alive=0;
 kit_enemy_release(12);kenemies[12].alive=0;
 kit_enemy_release(5);kenemies[5].alive=0;
 /* Lowest released slot 5 must be reused next */
 int s1=kit_spawn(0,kg.x+100*KQ,kg.y);assert(s1==5);
 int s2=kit_spawn(0,kg.x+100*KQ,kg.y);assert(s2==12);
 int s3=kit_spawn(0,kg.x+100*KQ,kg.y);assert(s3==27);
 /* Test wrap-around fallback: zero slot 0 directly without release */
 kenemies[0].alive=0;
 for(unsigned i=50;i<KE_MAX;i++){int s=kit_spawn(0,kg.x+100*KQ,kg.y);assert(s==(int)i);}
 /* Tail is saturated, cursor must wrap to find slot 0 */
 int swrap=kit_spawn(0,kg.x+100*KQ,kg.y);assert(swrap==0);
}
static void source_wave_timeline(void){
 fresh();kg.invincible=1;kg.autopilot=1;
 for(unsigned f=0;f<13u*60u*60u;f++){
  if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');
  assert(kg.scene!=K_WIN);
  kit_step();if(f%60==0)invariants();
 }
 for(unsigned i=0;i<KIT_WAVES;i++)assert(kg.wave_started[i]);
 printf("timeline: frame=%u spawned=%u kills=%u pending=",kg.frame,kg.spawned,kg.kills);
 unsigned pending=0;for(unsigned i=0;i<KIT_WAVES;i++)pending+=kg.wave_pending[i];printf("%u\n",pending);
 assert(kg.spawned>100&&kg.frame>=kg.endless_start&&kg.enemy_tier>=24);invariants();
}
int main(void){progression();world_coordinates();all_weapons();slot_partition();enemy_cursor_regression();source_wave_timeline();puts("Kit runtime PASS");return 0;}
