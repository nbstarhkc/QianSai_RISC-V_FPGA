/* Record a world once, then replay each tile's intersecting commands in their
   original order. All mutable pixels live in a private on-chip 80 x 64 target
   until its final copy to DDR. Overflow replays the complete prefix normally;
   no command or visual effect is dropped to make the frame fit. */
#include "game.h"
#include "tile.h"
#define FIRST_ROW 44u
#define COLUMNS ((W+TILE_COLS-1)/TILE_COLS)
#define BANDS (COLUMNS*((H-FIRST_ROW+TILE_ROWS-1)/TILE_ROWS))
#define COMMANDS 4096u
#define REFERENCES 24576u
#define NONE 65535u
typedef struct {
 uint32_t src;uint16_t op,phase;
 union {
  struct {uint32_t dst,ss,ds,color,key,flags;uint16_t w,h;} rect;
  struct {Affine map;uint32_t tint,add;} affine;
 } data;
} TileCommand;
typedef struct {uint16_t command,next;} TileReference;
static TileCommand list[COMMANDS] GCRAM;
static TileReference references[REFERENCES] GCRAM;
static uint16_t heads[BANDS],tails[BANDS];
static uint32_t framebuffer,count,used,current_phase;
static uint32_t record_start;
/* Default off: four same-board B(384) A/B runs all lost (10.55/11.25/15.58/18.07
   FPS vs ~34.7 with it off; best aligned-memcpy variant still -48.0%). The scalar
   CPU record+per-band replay costs more than the DDR short-read latency it removes.
   Kept as a gated experiment behind TIL1 and the '[' diagnostic toggle. */
uint32_t tile_present,tile_enabled=0,tile_recording;
uint32_t tile_commands,tile_references,tile_fallbacks;
uint32_t tile_build_ticks,tile_play_ticks;
static void account(unsigned phase,uint32_t elapsed){
 if(phase==0)cost_bg+=elapsed;else if(phase==1)cost_enemy+=elapsed;else cost_copy+=elapsed;
}
static void execute(const TileCommand *c,unsigned left,unsigned top,unsigned right,unsigned bottom,unsigned tiled){
 if(c->op==4){
  Affine map=c->data.affine.map;
  if(tiled){
   unsigned x=map.x>left?map.x:left,y=map.y>top?map.y:top;
   unsigned endx=map.x+map.w,endy=map.y+map.h;
   if(endx>right)endx=right;
   if(endy>bottom)endy=bottom;
   if(x>=endx||y>=endy)return;
   unsigned dx=x-map.x,dy=y-map.y;
   map.u=(int32_t)((int64_t)map.u+(int64_t)dx*map.du+(int64_t)dy*map.ru);
   map.v=(int32_t)((int64_t)map.v+(int64_t)dx*map.dv+(int64_t)dy*map.rv);
   map.x=(uint16_t)(x-left);map.y=(uint16_t)(y-top);
   map.w=(uint16_t)(endx-x);map.h=(uint16_t)(endy-y);
  }
  blit_affine(c->src,tiled?TILE_BASE:framebuffer,&map,c->data.affine.tint,c->data.affine.add);
 }else{
  unsigned offset=c->data.rect.dst-framebuffer,y=offset/STRIDE,x=offset%STRIDE/4;
  unsigned w=c->data.rect.w,h=c->data.rect.h,skipx=0,skipy=0;
  uint32_t dst=c->data.rect.dst;
  if(tiled){
   unsigned endx=x+w,endy=y+h;
   if(x<left){skipx=left-x;x=left;}if(y<top){skipy=top-y;y=top;}
   if(endx>right)endx=right;
   if(endy>bottom)endy=bottom;
   if(endx<=x||endy<=y)return;
   w=endx-x;h=endy-y;dst=TILE_BASE+(y-top)*TILE_STRIDE+(x-left)*4;
  }
  blit(c->op,c->src+skipy*c->data.rect.ss+skipx*4,dst,w,h,
       c->data.rect.ss,tiled?TILE_STRIDE:c->data.rect.ds,c->data.rect.color,c->data.rect.key,c->data.rect.flags);
 }
}
static void fallback(void){
 tile_recording=0;tile_fallbacks++;
 blit_batch_begin();
 for(unsigned i=0;i<count;i++)execute(&list[i],0,0,W,H,0);
 blit_fence();
}
static int reserve(unsigned x,unsigned y,unsigned w,unsigned h){
 unsigned first=y<FIRST_ROW?FIRST_ROW:y,end=y+h;if(end>H)end=H;
 if(first>=end)return 2;
 unsigned lo=(first-FIRST_ROW)/TILE_ROWS,hi=(end-1-FIRST_ROW)/TILE_ROWS;
 unsigned col0=x/TILE_COLS,col1=(x+w-1)/TILE_COLS;
 if(count==COMMANDS||used+(hi-lo+1)*(col1-col0+1)>REFERENCES){fallback();return 0;}
 list[count].phase=(uint16_t)current_phase;
 for(unsigned row=lo;row<=hi;row++)for(unsigned col=col0;col<=col1;col++){
  unsigned band=row*COLUMNS+col;
  references[used]=(TileReference){(uint16_t)count,NONE};
  if(heads[band]==NONE)heads[band]=(uint16_t)used;else references[tails[band]].next=(uint16_t)used;
  tails[band]=(uint16_t)used++;
 }
 return 1;
}
void tile_begin(uint32_t fb,unsigned software){
 tile_commands=tile_references=tile_build_ticks=tile_play_ticks=0;
 if(!tile_present||!tile_enabled||software||!affine_present)return;
 blit_fence();framebuffer=fb;count=used=current_phase=0;
 for(unsigned i=0;i<BANDS;i++)heads[i]=tails[i]=NONE;
 tile_recording=1;
 record_start=tick();
}
void tile_phase(unsigned phase){current_phase=phase;}
int tile_record_blit(uint32_t op,uint32_t src,uint32_t dst,uint32_t w,uint32_t h,
                     uint32_t ss,uint32_t ds,uint32_t color,uint32_t key,uint32_t flags){
 if(!tile_recording)return 0;
 unsigned offset=dst-framebuffer,y=offset/STRIDE,x=offset%STRIDE/4;
 if(op<1||op>3||dst<framebuffer||ds!=STRIDE||y>=H||w>W-x||h>H-y||
    (op!=OP_FILL&&src>=framebuffer&&src<framebuffer+H*STRIDE)){fallback();return 0;}
 if(!w||!h)return 1;
 int result=reserve(x,y,w,h);if(result!=1)return result!=0;
 TileCommand *c=&list[count++];c->op=(uint16_t)op;c->src=src;
 c->data.rect.dst=dst;c->data.rect.w=(uint16_t)w;c->data.rect.h=(uint16_t)h;
 c->data.rect.ss=ss;c->data.rect.ds=ds;c->data.rect.color=color;c->data.rect.key=key;c->data.rect.flags=flags;
 return 1;
}
int tile_record_affine(uint32_t src,uint32_t fb,const Affine *a,uint32_t tint,uint32_t add){
 if(!tile_recording)return 0;
 if(fb!=framebuffer||a->x+a->w>W||a->y+a->h>H||
    (src>=framebuffer&&src<framebuffer+H*STRIDE)){fallback();return 0;}
 if(!a->w||!a->h)return 1;
 int result=reserve(a->x,a->y,a->w,a->h);if(result!=1)return result!=0;
 TileCommand *c=&list[count++];c->op=4;c->src=src;c->data.affine.map=*a;c->data.affine.tint=tint;c->data.affine.add=add;
 return 1;
}
void tile_end(void){
 if(!tile_recording)return;
 tile_recording=0;tile_commands=count;tile_references=used;
 tile_build_ticks=tick()-record_start;uint32_t replay_start=tick();
 blit_batch_begin();
 for(unsigned band=0;band<BANDS;band++){
  unsigned left=(band%COLUMNS)*TILE_COLS,right=left+TILE_COLS;
  unsigned top=FIRST_ROW+(band/COLUMNS)*TILE_ROWS,bottom=top+TILE_ROWS;
  if(right>W)right=W;
  if(bottom>H)bottom=H;
  unsigned phase=0;uint32_t start=eng_cycles;
  for(unsigned node=heads[band];node!=NONE;node=references[node].next){
   const TileCommand *c=&list[references[node].command];
   if(c->phase!=phase){blit_fence();account(phase,eng_cycles-start);start=eng_cycles;phase=c->phase;}
   execute(c,left,top,right,bottom,1);
  }
  blit_fence();account(phase,eng_cycles-start);start=eng_cycles;
  blit(OP_COPY,TILE_BASE,framebuffer+top*STRIDE+left*4,right-left,bottom-top,TILE_STRIDE,STRIDE,0,0,0);
  /* Wait for the actual DDR B before reusing this band's RAM. */
  blit_fence();cost_bg+=eng_cycles-start;
 }
 blit_batch_end();
 tile_play_ticks=tick()-replay_start;
}
