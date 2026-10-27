#include <assert.h>
#include <stdio.h>
#include "../firmware/presentation.c"

static GcInput injected;
GcInput gc_poll(void){GcInput result=injected;memset(&injected,0,sizeof(injected));return result;}
static unsigned press(Presentation *p,unsigned bit){GcInput in={0};in.rise=(uint8_t)bit;return presentation_action(p,&in);}
int main(void){
 Presentation p;presentation_reset(&p,0);
 assert(p.n==3328&&p.sw==0&&p.size_index==2);
 assert(press(&p,GC_B)==1&&p.sw==1);
 assert(press(&p,GC_B)==0&&p.sw==1); /* direct selection is idempotent */
 assert(press(&p,GC_A)==1&&p.sw==0);
 assert(press(&p,GC_X)==1&&p.sw==1);
 assert(press(&p,GC_X)==1&&p.sw==0);
 assert(press(&p,GC_UP)==2&&p.n==3456);
 assert(press(&p,GC_DOWN)==2&&p.n==3328);
 for(unsigned i=0;i<600;i++)press(&p,GC_UP);
 assert(p.n==65536);for(unsigned i=0;i<600;i++)press(&p,GC_DOWN);
 assert(p.n==128);
 for(unsigned i=0;i<5;i++)press(&p,GC_RIGHT);
 assert(p.size_index==2);
 assert(press(&p,GC_Y)==3&&p.demo==1);
 presentation_reset(&p,0);
 GcInput load={0};load.rt=200;load.rise=GC_RIGHT;
 assert(presentation_action(&p,&load)==5&&p.background==1&&p.size_index==2);
 load.rise=GC_LEFT;assert(presentation_action(&p,&load)==5&&p.background==0&&p.size_index==2);
 presentation_reset(&p,1);assert(p.n==288);
 assert(press(&p,GC_UP)==0&&p.n==288); /* directions remain movement */
 GcInput in={0};in.rise=GC_UP;in.rt=200;assert(presentation_action(&p,&in)==2&&p.n==304);
 for(unsigned i=0;i<100;i++)presentation_action(&p,&in);
 assert(p.n==KE_MAX);
 in=(GcInput){0};in.back=1;assert(presentation_action(&p,&in)==4&&p.menu);
 presentation_reset(&p,0);
 for(unsigned i=0;i<2;i++)presentation_sample(&p,1666667,1000000,0);
 assert(!p.valid[0]);
 for(unsigned i=0;i<30;i++)presentation_sample(&p,1666667,1000000,0);
 assert(p.valid[0]&&p.fps100[0]==5999&&p.work100[0]==1000);
 press(&p,GC_B);assert(!p.frames&&p.warm==2&&!p.valid[1]);
 for(unsigned i=0;i<3;i++)presentation_sample(&p,200000000,180000000,119);
 assert(p.fps100[1]==50&&p.work100[1]==180000);
 press(&p,GC_UP);assert(!p.valid[0]&&!p.valid[1]);
 char value[16];fixed100(5999,value);assert(!strcmp(value,"59.99"));
 fixed100(50,value);assert(!strcmp(value,"0.50"));
 /* A short B/Y press during slow CPU rendering is latched, not applied
    mid-frame and not erased by the next released snapshot. */
 memset(&pending,0,sizeof(pending));input_active=1;
 injected.rise=GC_B;service_input();injected.rise=GC_Y;service_input();
 GcInput event=take_input();assert((event.rise&(GC_B|GC_Y))==(GC_B|GC_Y));
 assert(take_input().rise==0);
 puts("Live demo controls, bounds, timing, stale-rate reset, short-tap queue PASS");
 return 0;
}
