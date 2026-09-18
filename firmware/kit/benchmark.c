/* Explicit M diagnostic: deterministic CPU work with no rendering. The normal
   input loop never runs this automatically. No persistent save is written. */
#include "../game.h"
#include "demo.h"
#include "visual.h"
static uint32_t hash_bytes(uint32_t hash,const void *data,unsigned size){
 const uint8_t *bytes=data;while(size--)hash=(hash^*bytes++)*16777619u;return hash;
}
void kit_benchmark(void){
 uart_drain();kg.random=0x17853921u;kit_demo_begin(3);
 for(unsigned i=0;i<8;i++)kit_cpu_cycles[i]=0;
 unsigned first=kg.frame,calls=0;uint32_t total=0;
 while(kg.frame-first<3600u){
  if(kg.scene==K_DRAFT||kg.scene==K_CHEST)kit_input('f');
  uint32_t before=tick();kit_demo_step();total+=tick()-before;calls++;
  /* Drawing flushes CPU data at frame completion. Retain a comparable cache
     boundary without including the flush itself in the simulation timer. */
  if(!(calls&1u))sync_cache();
  if(calls>20000u)fail(0xb01);
 }
 KState state=kg;state.notice=0;
 uint32_t hash=hash_bytes(2166136261u,&state,sizeof(state));
 hash=hash_bytes(hash,kenemies,sizeof(kenemies));hash=hash_bytes(hash,kprojectiles,sizeof(kprojectiles));
 hash=hash_bytes(hash,kdrops,sizeof(kdrops));hash=hash_bytes(hash,keffects,sizeof(keffects));
 hash=hash_bytes(hash,kprops,sizeof(kprops));
 puts_("BENCH begin\r\n");report(" ticks=",kg.frame-first);report(" calls=",calls);report(" cycles=",total);
 for(unsigned i=0;i<8;i++){puts_(" c");putc_((char)('0'+i));putc_('=');hex(kit_cpu_cycles[i]);puts_("\r\n");kit_cpu_cycles[i]=0;}
 report(" state_hash=",hash);puts_("BENCH end\r\n");
 kit_demo_mode=0;god_mode=auto_dodge_on=0;reset_game();
}
