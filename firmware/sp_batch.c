/* op9 compact-sprite feeder for the Kit.
 *
 * Four sprites share one 20-word ring descriptor.  sprite_batch (APB page
 * 0x09) expands each 4-word record into an ordinary affine command, so the
 * engine still sees the same pixel path; only the submit/descriptor overhead
 * is amortised 4:1.  ring_slot()/ring_flush_all() call sp_flush() before
 * stealing a slot, which keeps a half-filled group from being interleaved
 * with a normal command.
 */
#include "game.h"
extern uint32_t *blit_ring_slot_raw(void);
extern void blit_ring_commit_raw(void);

unsigned sp_cnt;
static uint32_t *sp_slot;
uint32_t sp_cell_owner;

void sp_flush(void){
 if(!sp_cnt)return;
 /* Off-screen + zero scale pads: sprite_batch's bbox reject drops them. */
 for(unsigned k=sp_cnt;k<4u;k++){
  uint32_t *w=sp_slot+1+4u*k;
  w[0]=((uint32_t)(uint16_t)30000u<<16)|(uint32_t)(uint16_t)30000u;
  w[1]=0u;w[2]=0u;w[3]=0u;
 }
 blit_ring_commit_raw();
 sp_cnt=0;
}

void sp_draw_cell(int cell,int x,int y,uint32_t tint,uint32_t add,int ang,int flip){
 if(sp_cnt==0u){
  sp_slot=blit_ring_slot_raw();
  sp_slot[0]=9u;
 }
 uint32_t *w=sp_slot+1+4u*sp_cnt;
 w[0]=((uint32_t)(uint16_t)y<<16)|(uint32_t)(uint16_t)x;
 w[1]=tint;
 w[2]=add;
 w[3]=(1u<<25)                              /* raw=1 compact convention */
     |((flip?1u:0u)<<24)
     |(((uint32_t)cell>>5)&1u)<<23
     |(((tint>>24)&255u)<<15)
     |((uint32_t)(cell&31)<<10)
     |((uint32_t)ang&1023u);
 if(++sp_cnt==4u){blit_ring_commit_raw();sp_cnt=0u;}
}
