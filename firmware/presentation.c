/* Two filming demos: basic black/FILL motion and interactive alpha/key game.
   Live HUD and input polling count toward timing; no historical FPS is shown. */
#include "presentation.h"
#include "kit/demo.h"
#include <string.h>

static Presentation live GC_DDR;
static GcInput pending GC_DDR;
static unsigned input_active GC_DDR;
static unsigned verbose GC_DDR;
static uint32_t frame_sw GC_DDR,frame_cmds GC_DDR,frame_engine GC_DDR,frame_work GC_DDR;

static void reset_window(Presentation *p,unsigned clear){
 p->elapsed=p->work=0;p->frames=p->miss=0;p->warm=2;
 if(clear){p->valid[0]=p->valid[1]=0;p->fps100[0]=p->fps100[1]=0;}
}
void presentation_reset(Presentation *p,unsigned demo){
 memset(p,0,sizeof(*p));p->demo=demo;p->n=demo?288u:3328u;p->background=0u;
 p->size_index=2;reset_window(p,1);
}
unsigned presentation_action(Presentation *p,const GcInput *in){
 if(in->back){p->menu=1;return 4;}
 if((in->rise&GC_Y)||in->ch=='y'){p->demo^=1u;return 3;}
 unsigned sw=p->sw;
 if((in->rise&GC_A)||in->ch=='h'||in->ch=='$')sw=0;
 else if((in->rise&GC_B)||in->ch=='c'||in->ch=='&')sw=1;
 else if((in->rise&GC_X)||in->ch=='t'||in->ch=='x')sw^=1;
 if(sw!=p->sw){p->sw=sw;reset_window(p,0);p->valid[sw]=0;return 1;}
 unsigned n=p->n,size=p->size_index,background=p->background;
 /* In game mode all ordinary directions still move the player. Hold RT to
    use up/down as load controls. Basic mode uses arrows to tune its load. */
 if(!p->demo||in->rt>128){
  unsigned step=p->demo?16u:128u,cap=p->demo?KE_MAX:65536u;
  if((in->rise&GC_UP)||in->ch=='+')p->n=p->n<=cap-step?p->n+step:cap;
  if((in->rise&GC_DOWN)||in->ch=='-')p->n=p->n>step?p->n-step:step;
  if(!p->demo){
   if(in->rt>128||in->ch=='['||in->ch==']'){
    if((in->rise&GC_LEFT)||in->ch=='[')p->background=(p->background+SOLID_BACKGROUND_COUNT-1u)%SOLID_BACKGROUND_COUNT;
    if((in->rise&GC_RIGHT)||in->ch==']')p->background=(p->background+1u)%SOLID_BACKGROUND_COUNT;
   }else{
    if(in->rise&GC_LEFT)p->size_index=p->size_index?p->size_index-1:4;
    if(in->rise&GC_RIGHT)p->size_index=(p->size_index+1)%5;
   }
  }
 }
 if(n!=p->n||size!=p->size_index){reset_window(p,1);return 2;}
 if(background!=p->background){reset_window(p,1);return 5;}
 return 0;
}
void presentation_sample(Presentation *p,uint32_t elapsed,uint32_t work,uint32_t miss){
 if(p->warm){p->warm--;return;}
 p->elapsed+=elapsed;p->work+=work;p->frames++;p->miss+=miss;
 if(p->elapsed>=50000000u){
  p->fps100[p->sw]=(uint32_t)((uint64_t)p->frames*10000000000ull/p->elapsed);
  p->work100[p->sw]=(uint32_t)(p->work/p->frames/1000u);
  p->valid[p->sw]=1;p->elapsed=p->work=0;p->frames=0;
 }
}
/* The slow software renderer services input between tiles/sprite rows. Queue
   edges, but apply them only at frame boundaries: never mix two backends in
   one frame. This preserves short B/Y taps even during a multi-second frame. */
static void service_input(void){
 if(!input_active)return;
 GcInput in=gc_poll();pending.pad=in.pad;pending.rise|=in.rise;
 pending.ax=in.ax;pending.ay=in.ay;pending.rt=in.rt;
 pending.back|=in.back;pending.hold|=in.hold;pending.grab|=in.grab;
 if(!pending.ch)pending.ch=in.ch;
}
static GcInput take_input(void){
 service_input();GcInput in=pending;memset(&pending,0,sizeof(pending));return in;
}
static void fixed100(uint32_t value,char out[16]){
 char rev[10];unsigned n=0,whole=value/100;
 do{rev[n++]=(char)('0'+whole%10);whole/=10;}while(whole);
 unsigned i=0;while(n)out[i++]=rev[--n];out[i++]='.';
 out[i++]=(char)('0'+value/10%10);out[i++]=(char)('0'+value%10);out[i]=0;
}
static void rate(uint32_t fb,int x,int y,unsigned backend){
 char text[16];
 if(live.valid[backend])fixed100(live.fps100[backend],text);
 else memcpy(text,"--.--",6);
 ui_label(fb,x,y,text,backend==live.sw?0xff6affb0u:0xffa0b0c0u);
}
static void hud(uint32_t fb){
 ui_set_software(live.sw);ui_geom_begin(fb);
 ui_rect(fb,0,0,W,60,0xff07111bu);ui_rect(fb,0,H-30,W,30,0xff07111bu);
 ui_text_begin();
 ui_label(fb,8,4,live.demo?"DEMO 2  DODGE / COLLECT":"DEMO 1  SOLID BULLETS",0xffffffffu);
 ui_label(fb,410,4,live.sw?"LIVE CPU SOFTWARE":"LIVE FPGA ENGINE",live.sw?0xffffb060u:0xff6affb0u);
 ui_label(fb,8,19,"HW FPS",0xffffffffu);rate(fb,72,19,0);
 ui_label(fb,152,19,"CPU FPS",0xffffffffu);rate(fb,224,19,1);
 ui_label(fb,312,19,"N",0xffa0b0c0u);ui_num(fb,336,19,live.n,0xffffffffu);
 if(live.demo){
  ui_label(fb,414,19,"ALPHA + KEY ON",0xff6affb0u);
  ui_label(fb,8,35,"HP",0xffffffffu);ui_num(fb,40,35,kit_trial_hp,0xffffffffu);
  ui_label(fb,88,35,"SCORE",0xffffffffu);ui_num(fb,144,35,kit_trial_score,0xffffd070u);
  ui_label(fb,232,35,"HITS",0xffffffffu);ui_num(fb,280,35,kit_trial_hits,0xffffffffu);
  ui_label(fb,344,35,"VISIBLE",0xffffffffu);ui_num(fb,416,35,live_count(),0xffffffffu);
 }else{
  ui_label(fb,414,19,"BG",0xffa0b0c0u);ui_num(fb,438,19,live.background,0xffffffffu);
  ui_label(fb,472,19,"SIZE",0xffa0b0c0u);ui_num(fb,520,19,1u<<live.size_index,0xffffffffu);
  ui_label(fb,8,35,"FULLSCREEN BACKGROUND  OPAQUE FILL  640X480",0xffa0b0c0u);
 }
 ui_label(fb,8,49,"GREEN CURRENT / GREY LAST  FPS INCLUDES HUD",0xffa0b0c0u);
 ui_label(fb,8,H-27,"A HARDWARE  B CPU  X TOGGLE  Y OTHER DEMO  START MENU",0xffffffffu);
 ui_label(fb,8,H-13,live.demo?"STICK / DPAD MOVE  RT+UP/DOWN LOAD  TOUCH ORBS TO SCORE":"UP/DOWN COUNT  LEFT/RIGHT SIZE  RT+LEFT/RIGHT BG  H/C BACKEND",0xff80b8d0u);
 ui_end();
}
static void log_state(const char *event){
 puts_("\r\nLIVE ");puts_(event);puts_(" demo=");hex(live.demo+1);
 puts_(" sw=");hex(live.sw);puts_(" n=");hex(live.n);
 puts_(" size=");hex(1u<<live.size_index);
 puts_(" bg=");hex(live.background);
 puts_(" hp=");hex(kit_trial_hp);puts_(" score=");hex(kit_trial_score);
 puts_(" hits=");hex(kit_trial_hits);puts_(" moves=");hex(kit_trial_moves);
 puts_(" x=");hex((uint32_t)kg.x);puts_(" y=");hex((uint32_t)kg.y);
 puts_(" hw100=");hex(live.fps100[0]);puts_(" cpu100=");hex(live.fps100[1]);
 puts_(" miss=");hex(live.miss);puts_(" uf=");hex(V(0x18));puts_(" axi=");hex(V(0x1c));puts_("\r\n");
 puts_("LIVE frame sw=");hex(frame_sw);puts_(" cmds=");hex(frame_cmds);
 puts_(" eng=");hex(frame_engine);puts_(" work=");hex(frame_work);puts_("\r\n");
}
static void start_scene(unsigned demo){
 presentation_reset(&live,demo);
 if(demo){
  kit_upload();kit_init(0x17853921u);kit_storm_reset();kit_storm_begin(0);
  kit_storm_set(live.n);kit_trial_game=kit_storm_key_on=1;
 }else solid_live_reset(live.n,1u<<live.size_index);
 memset(&pending,0,sizeof(pending));gc_reset_input();log_state("enter");
}
static int menu(uint32_t *fb,unsigned selected){
 gc_reset_input();
 for(;;){
  GcInput in=gc_poll();
  if(in.back||(in.rise&GC_B))return -1;
  if((in.rise&(GC_LEFT|GC_RIGHT|GC_UP|GC_DOWN|GC_Y))||in.ch=='y')selected^=1;
  if(in.ch=='1')return 0;
  if(in.ch=='2')return 1;
  if(in.rise&GC_A)return (int)selected;
  ui_set_software(0);ui_geom_begin(*fb);ui_rect(*fb,0,0,W,H,0xff07111bu);
  ui_rect(*fb,20,116+(int)selected*94,600,78,0xff17364au);ui_text_begin();
  ui_label(*fb,40,44,"COMPETITION DYNAMIC DEMOS",0xffffffffu);
  ui_label(*fb,40,73,"640X480 HDMI  /  LIVE HARDWARE AND CPU COMPARISON",0xff90b8d0u);
  ui_label(*fb,40,134,"1  BASIC SOLID BULLETS",0xff6affb0u);
  ui_label(*fb,40,158,"BLACK BACKGROUND / MOVING OPAQUE SQUARES",0xffc0d0e0u);
  ui_label(*fb,40,228,"2  INTERACTIVE DODGE / COLLECT",0xffffd070u);
  ui_label(*fb,40,252,"MOVING SPRITES / CONTACT DAMAGE / ALPHA + COLOR KEY",0xffc0d0e0u);
  ui_label(*fb,40,342,"DPAD SELECT  A START  B / START BACK TO LAUNCHER",0xffffffffu);
  ui_label(*fb,40,374,"IN DEMO: A HARDWARE / B CPU / X TOGGLE / Y OTHER",0xff90b8d0u);
  ui_label(*fb,40,406,"FPS IS MEASURED LIVE. NO PRESET OR BENCHMARK VALUES.",0xff90b8d0u);
  ui_end();*fb=present(*fb);
  if(in.hold)gc_hold_for_capture(*fb);
 }
}
void gc_run_presentation(uint32_t *fbin){
 uint32_t fb=*fbin,saved_triple=triple_buffer;triple_buffer=0;
 blit_fence();present_wait();unsigned selected=0;input_active=verbose=0;
 for(;;){
  int choice=menu(&fb,selected);if(choice<0)break;
  start_scene((unsigned)choice);input_active=1;render_input_service=service_input;
  uint32_t last=tick(),scan=V(0x14),log_at=last;
  for(;;){
   GcInput in=take_input();unsigned action=presentation_action(&live,&in);
   if(in.ch=='!')verbose^=1u;
   if(action==4){selected=live.demo;break;}
   if(action==3){start_scene(live.demo);last=log_at=tick();scan=V(0x14);continue;}
   if(action==2){
    if(live.demo)kit_storm_set(live.n);
    else {solid_live_reset(live.n,1u<<live.size_index);solid_live_set_background(live.background);}
   }
   if(action==5&&!live.demo)solid_live_set_background(live.background);
   if(action){blit_fence();sync_cache();log_state(action==1?"backend":(action==5?"background":"load"));last=tick();scan=V(0x14);}
   if(in.hold){log_state("hold");gc_hold_for_capture(fb);reset_window(&live,0);last=tick();scan=V(0x14);}
   uint32_t t0=tick(),eng0=B(0x60),cmd0=blit_cmds;
   if(live.demo){
    kit_set_keys((uint8_t)(in.rt>128?0:in.pad&15u));kit_set_analog(in.ax,in.ay);
    kit_demo_step();draw_world(fb,(int)live.sw);
   }else solid_live_frame(fb,live.n,1u<<live.size_index,live.sw);
   hud(fb);sync_cache();barrier();uint32_t work=tick()-t0;
   frame_sw=live.sw;frame_cmds=blit_cmds-cmd0;frame_engine=B(0x60)-eng0;frame_work=work;
   fb=present(fb);uint32_t now=tick(),sc=V(0x14),delta=sc-scan;
   presentation_sample(&live,now-last,work,delta>1?delta-1:0);
   last=now;scan=sc;
   if(verbose&&(uint32_t)(now-log_at)>=200000000u){log_state("rate");log_at=tick();}
  }
  input_active=0;render_input_service=0;kit_demo_mode=0;gc_reset_input();
 }
 render_input_service=0;input_active=0;kit_demo_mode=0;
 ui_set_software(0);triple_buffer=saved_triple;*fbin=fb;gc_reset_input();
}
