/* Standalone moving bullets on a full 640x480 panel.  The default background
   is still black; live presentation mode can replace it with one of two
   generated full-screen pictures without changing the bullet workload. */
#include "game.h"
#include "gc_common.h"
#define SOLID_CAP 65536u
#define SOLID_WARM 10u
#define SOLID_FRAMES 60u
#define SOLID_REF 0x00680000u
#define SOLID_BG_SRC 0x00680000u
#define SOLID_BG_COUNT 3u
#define SOLID_BG 0xff000000u
#define SOLID_FG 0xff40e0ffu
#define SOLID_RAM __attribute__((section(".gcram")))
typedef struct {int16_t x,y;int8_t dx,dy;uint16_t pad;} SolidBullet;
typedef struct {
 uint64_t elapsed,work,engine;
 uint32_t n,size,sw,peak,miss,hash_begin,hash_end,commands,uf,axi;
} SolidResult;
static SolidBullet solid_bullets[SOLID_CAP] SOLID_RAM;
static SolidResult solid_summary[5][3] SOLID_RAM;
static uint32_t solid_seed SOLID_RAM;
static unsigned solid_background SOLID_RAM;
static uint32_t solid_rand(void){
 solid_seed^=solid_seed<<13;solid_seed^=solid_seed>>17;solid_seed^=solid_seed<<5;
 return solid_seed;
}
static void solid_init(unsigned n,unsigned size){
 solid_seed=0x71342ab9u;
 for(unsigned i=0;i<n;i++){
  SolidBullet *b=&solid_bullets[i];
  b->x=(int16_t)(solid_rand()%(W-size+1u));b->y=(int16_t)(solid_rand()%(H-size+1u));
  b->dx=(int8_t)(1u+solid_rand()%3u);b->dy=(int8_t)(1u+solid_rand()%3u);
  if(solid_rand()&1u)b->dx=(int8_t)-b->dx;
  if(solid_rand()&1u)b->dy=(int8_t)-b->dy;
  b->pad=0;
 }
}
static uint32_t solid_hash(unsigned n){
 uint32_t h=2166136261u;
 const unsigned char *p=(const unsigned char *)solid_bullets;
 for(unsigned i=0;i<n*sizeof(SolidBullet);i++){h^=p[i];h*=16777619u;}
 return h;
}
static void solid_step(unsigned n,unsigned size){
 for(unsigned i=0;i<n;i++){
  SolidBullet *b=&solid_bullets[i];int x=b->x+b->dx,y=b->y+b->dy;
  if(x<0){x=0;b->dx=(int8_t)-b->dx;}
  if(x>W-(int)size){x=W-(int)size;b->dx=(int8_t)-b->dx;}
  if(y<0){y=0;b->dy=(int8_t)-b->dy;}
  if(y>H-(int)size){y=H-(int)size;b->dy=(int8_t)-b->dy;}
  b->x=(int16_t)x;b->y=(int16_t)y;
 }
}
static void solid_cpu_fill(uint32_t fb,unsigned w,unsigned h,uint32_t color){
 for(unsigned y=0;y<h;y++){
  volatile uint32_t *row=(volatile uint32_t *)(uintptr_t)(fb+y*STRIDE);
  for(unsigned x=0;x<w;x++)row[x]=color;
 }
}
static uint32_t solid_background_pixel(unsigned background,unsigned x,unsigned y){
 if(background==0u)return SOLID_BG;
 if(background==1u){
  uint32_t r=3u+(x*9u)/((W>1u)?W-1u:1u);
  uint32_t g=8u+(y*20u)/((H>1u)?H-1u:1u);
  uint32_t b=24u+(x*28u+y*12u)/(W+H);
  if((x%80u)<2u||(y%60u)<2u){r+=10u;g+=26u;b+=34u;}
  if((((x/32u)+(y/32u))&1u)==0u){g+=4u;b+=8u;}
  return 0xff000000u|(r<<16)|(g<<8)|b;
 }
 {
  uint32_t r=25u+(y*34u)/((H>1u)?H-1u:1u);
  uint32_t g=4u+(x*8u+y*5u)/(W+H);
  uint32_t b=13u+(x*18u)/((W>1u)?W-1u:1u);
  if((x%96u)<2u||(y%48u)<2u){r+=34u;g+=10u;b+=8u;}
  if((((x/48u)+(y/24u))&1u)==0u){r+=8u;b+=6u;}
  return 0xff000000u|(r<<16)|(g<<8)|b;
 }
}
static void solid_make_background(unsigned background){
 if(background>=SOLID_BG_COUNT)background=0u;
 for(unsigned y=0;y<H;y++)
  for(unsigned x=0;x<W;x++)
   REG(SOLID_BG_SRC+y*STRIDE+x*4u)=solid_background_pixel(background,x,y);
 sync_cache();barrier();solid_background=background;
}
static void solid_cpu_copy(uint32_t fb,uint32_t src,unsigned w,unsigned h){
 for(unsigned y=0;y<h;y++){
  volatile uint32_t *dst=(volatile uint32_t *)(uintptr_t)(fb+y*STRIDE);
  volatile const uint32_t *row=(volatile const uint32_t *)(uintptr_t)(src+y*STRIDE);
  for(unsigned x=0;x<w;x++)dst[x]=row[x];
 }
}
static void solid_draw(uint32_t fb,unsigned n,unsigned size,unsigned sw){
 if(sw){
  if(solid_background==0u)solid_cpu_fill(fb,W,H,SOLID_BG);
  else solid_cpu_copy(fb,SOLID_BG_SRC,W,H);
  for(unsigned i=0;i<n;i++)solid_cpu_fill(fb+(unsigned)solid_bullets[i].y*STRIDE+
    (unsigned)solid_bullets[i].x*4u,size,size,SOLID_FG);
 }else{
  blit_batch_begin();
  if(solid_background==0u)fill_rect(fb,0,0,W,H,SOLID_BG);
  else blit(OP_COPY,SOLID_BG_SRC,fb,W,H,STRIDE,STRIDE,0,0,0);
  for(unsigned i=0;i<n;i++)fill_rect(fb,(unsigned)solid_bullets[i].x,
    (unsigned)solid_bullets[i].y,size,size,SOLID_FG);
  blit_batch_end();
 }
}
/* Reuse exactly the benchmark's movement and FILL/CPU paths in live mode. */
void solid_live_reset(unsigned n,unsigned size){solid_init(n,size);solid_make_background(0u);}
void solid_live_set_background(unsigned background){solid_make_background(background);}
void solid_live_frame(uint32_t fb,unsigned n,unsigned size,unsigned sw){
 solid_step(n,size);solid_draw(fb,n,size,sw);
}
static void solid_field(const char *name,uint32_t value){puts_(name);hex(value);}
static void solid_report(const char *tag,const SolidResult *r,unsigned repeat){
 puts_("\r\nSOLID ");puts_(tag);
 solid_field(" size=",r->size);solid_field(" n=",r->n);solid_field(" sw=",r->sw);
 solid_field(" repeat=",repeat);solid_field(" frames=",SOLID_FRAMES);
 solid_field(" elapsed_hi=",(uint32_t)(r->elapsed>>32));solid_field(" elapsed_lo=",(uint32_t)r->elapsed);
 solid_field(" work=",(uint32_t)(r->work/SOLID_FRAMES));solid_field(" peak=",r->peak);
 solid_field(" eng=",(uint32_t)(r->engine/SOLID_FRAMES));solid_field(" miss=",r->miss);
 solid_field(" cmds=",r->commands);solid_field(" hash_begin=",r->hash_begin);
 solid_field(" hash_end=",r->hash_end);solid_field(" uf=",r->uf);solid_field(" axi=",r->axi);
 puts_("\r\n");
}
static SolidResult solid_measure(uint32_t *fbp,unsigned n,unsigned size,unsigned sw){
 SolidResult r={0};r.n=n;r.size=size;r.sw=sw;
 solid_init(n,size);r.hash_begin=solid_hash(n);
 uint32_t fb=*fbp,last=0,scan=0;
 for(unsigned frame=0;frame<SOLID_WARM+SOLID_FRAMES;frame++){
  uint32_t t0=tick(),eng0=B(0x60),cmd0=blit_cmds;
  solid_step(n,size);solid_draw(fb,n,size,sw);sync_cache();barrier();
  uint32_t work=tick()-t0,engine=B(0x60)-eng0;
  uint32_t commands=blit_cmds-cmd0;
  fb=present(fb);
  uint32_t now=tick(),sc=V(0x14);
  if(frame>=SOLID_WARM){
   r.elapsed+=(uint32_t)(now-last);r.work+=work;r.engine+=engine;
   if(work>r.peak)r.peak=work;
   uint32_t delta=sc-scan;if(delta>1u)r.miss+=delta-1u;
   r.commands=commands;
  }
  last=now;scan=sc;
 }
 r.hash_end=solid_hash(n);r.uf=V(0x18);r.axi=V(0x1c);*fbp=fb;
 return r;
}
static int solid_pass(const SolidResult *r){
 return !r->miss&&!r->uf&&!r->axi&&r->work/SOLID_FRAMES<=1666667u;
}
static int solid_probe(uint32_t *fb,unsigned n,unsigned size,unsigned repeat){
 SolidResult r=solid_measure(fb,n,size,0);solid_report("probe",&r,repeat);
 return solid_pass(&r);
}
static unsigned solid_limit(uint32_t *fb,unsigned size){
 unsigned low=0,high=256;
 while(solid_probe(fb,high,size,1)){
  low=high;if(high==SOLID_CAP)return high;
  high*=2;if(high>SOLID_CAP)high=SOLID_CAP;
 }
 while(high-low>1u){
  unsigned middle=(low+high)/2u;
  if(solid_probe(fb,middle,size,1))low=middle;else high=middle;
 }
 /* A threshold pass must survive three independent replay windows. */
 while(low){
  unsigned ok=1;
  for(unsigned repeat=1;repeat<=3;repeat++)if(!solid_probe(fb,low,size,repeat))ok=0;
  if(ok)break;
  low--;
 }
 if(low<SOLID_CAP)for(unsigned repeat=1;repeat<=3;repeat++)solid_probe(fb,low+1u,size,repeat);
 return low;
}
static void solid_reference_save(void){
 sync_cache();barrier();uint32_t front=V(0x10);
 for(unsigned i=0;i<W*H;i++)REG(SOLID_REF+i*4u)=REG(front+i*4u);
 sync_cache();barrier();
}
static unsigned solid_reference_check(void){
 sync_cache();barrier();uint32_t front=V(0x10);unsigned bad=0;
 for(unsigned i=0;i<W*H;i++)if(REG(SOLID_REF+i*4u)!=REG(front+i*4u))bad++;
 return bad;
}
static void solid_final_hud(uint32_t fb){
 ui_set_software(0);ui_geom_begin(fb);
 ui_rect(fb,0,0,W,119,SOLID_BG);ui_text_begin();
 ui_label(fb,8,4,"SOLID BULLETS  640X480  BLACK  60 FRAMES",0xffffffffu);
 ui_label(fb,8,19,"SIZE     MAX N    HW MS    CPU MS    SPEED X100",0xffa0c0d0u);
 for(unsigned i=0;i<5;i++){
  SolidResult *h=&solid_summary[i][0],*c=&solid_summary[i][1];int y=35+(int)i*16;
  ui_num(fb,8,y,h->size,0xffffffffu);ui_num(fb,80,y,h->n,SOLID_FG);
  ui_num(fb,200,y,(uint32_t)(h->work/SOLID_FRAMES/100000u),0xffffffffu);
  ui_num(fb,304,y,(uint32_t)(c->work/SOLID_FRAMES/100000u),0xffffffffu);
  ui_num(fb,424,y,(uint32_t)(c->elapsed*100u/h->elapsed),0xffffc060u);
 }
 ui_end();
}
void gc_run_solid_barrage(uint32_t *fbin){
 uint32_t saved_triple=triple_buffer,fb=*fbin;triple_buffer=0;
 blit_fence();present_wait();gc_reset_input();
 puts_("\r\nSOLID begin width=00000280 height=000001e0 warm=0000000a frames=0000003c seed=71342ab9\r\n");
 for(unsigned i=0;i<5;i++){
  unsigned size=1u<<i,n=solid_limit(&fb,size);
  for(;;){
  solid_summary[i][0]=solid_measure(&fb,n,size,0);
  solid_report("hardware",&solid_summary[i][0],1);solid_reference_save();
  solid_summary[i][1]=solid_measure(&fb,n,size,1);
  solid_report("cpu",&solid_summary[i][1],1);
  unsigned bad=solid_reference_check();
  solid_summary[i][2]=solid_measure(&fb,n,size,0);
  solid_report("hardware_after",&solid_summary[i][2],1);
  bad+=solid_reference_check();
  puts_("\r\nSOLID audit");solid_field(" size=",size);solid_field(" n=",n);solid_field(" bad=",bad);puts_("\r\n");
  if(bad||solid_summary[i][0].uf||solid_summary[i][0].axi||
    solid_summary[i][1].uf||solid_summary[i][1].axi||
    solid_summary[i][2].uf||solid_summary[i][2].axi||
    solid_summary[i][0].hash_begin!=solid_summary[i][1].hash_begin||
    solid_summary[i][0].hash_end!=solid_summary[i][1].hash_end||
    solid_summary[i][0].hash_end!=solid_summary[i][2].hash_end)fail(0x760);
  if(solid_pass(&solid_summary[i][0])&&solid_pass(&solid_summary[i][2])){
   puts_("\r\nSOLID selected");solid_field(" size=",size);solid_field(" n=",n);
   solid_field(" bad=",bad);puts_("\r\n");break;
  }
  /* Near the refresh boundary a short pass can be intermittent. Preserve
     every rejected pair, then lower by one and confirm three fresh windows. */
  do{
   if(!n)fail(0x761);
   n--;
   unsigned ok=1;
   for(unsigned repeat=1;repeat<=3;repeat++)if(!solid_probe(&fb,n,size,repeat))ok=0;
   if(ok)break;
  }while(n);
  }
 }
 /* Keep the requested 4x4 scene under a results overlay drawn only after timing. */
 solid_init(solid_summary[2][0].n,4);for(unsigned i=0;i<70;i++)solid_step(solid_summary[2][0].n,4);
 solid_draw(fb,solid_summary[2][0].n,4,0);solid_final_hud(fb);fb=present(fb);
 puts_("\r\nSOLID end\r\n");gc_hold_for_capture(fb);
 triple_buffer=saved_triple;*fbin=fb;gc_reset_input();
}
