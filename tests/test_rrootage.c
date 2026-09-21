/* Execute the original game and the real main adapter with checked DMA calls. */
#define GC_TEST_COMMON
#include "gc_host.h"
#include <zlib.h>
#include "../game_center/firmware/rrootage/rr_port.c"
#undef printf
#undef fprintf
#undef snprintf
#undef exit
#include "../game_center/firmware/rrootage/player_sim.h"
#define RR_BOARD
#include "../game_center/firmware/rrootage/rr_wide.h"

static unsigned frames,affines,modes_seen,seen[4];
uint32_t eng_cycles,stage_eng[8];
/* Diagnostics the board adapter reports; the host model has no command ring. */
uint32_t ring_flushes,ring_stalls,ring_flush_ticks;
#define CASE_FRAMES 600
static int last_x,moves;
extern void rr_test_stage(int,int);
extern void boss_damage(int);
extern int mode;
GcInput gc_poll(void){
    GcInput in={0};
    if(frames>=160*CASE_FRAMES+2){in.back=1;return in;}
    if(frames>=2){
        unsigned test=(frames-2)/CASE_FRAMES,phase=(frames-2)%CASE_FRAMES;
        if(!phase){rr_test_stage(test%40,test/40);last_x=ship.x;}
        if(phase==10){assert(ship.x>last_x);moves++;}
        if(phase==200||phase==250||phase==350)boss_damage(100000);
        in.pad=16|((phase%120)<60?2:1);in.rise=phase==0?16:0;
        seen[test/40]++;modes_seen|=1u<<(test/40);
    }
    frames++;return in;
}
void gc_reset_input(void){}
void gc_uart_report(const char* t,const char* g){(void)t;(void)g;}
void gc_capture(uint32_t f){(void)f;}
void gc_hold_for_capture(uint32_t f){(void)f;}
void uart_service(void){host_time+=1666667;}
void blit_textures_changed(void){}
int gc_inflate(const uint8_t* p,uint32_t n,void* dst,uint32_t total,const uint32_t* pal){
    assert(!pal);z_stream z={0};z.next_in=(void*)p;z.avail_in=n;z.next_out=dst;z.avail_out=total;
    assert(inflateInit2(&z,-15)==Z_OK);assert(inflate(&z,Z_FINISH)==Z_STREAM_END);
    unsigned result=z.total_out;inflateEnd(&z);return result;
}
void fill_rect(uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint32_t c){
    (void)c;assert(fb!=host_front);assert(w&&h&&x+w<=640&&y+h<=360);
}
void blit_affine(uint32_t src,uint32_t fb,const Affine* a,uint32_t tint,uint32_t add){
    (void)tint;assert(fb!=host_front);assert(a->w&&a->h&&a->x+a->w<=560&&a->y+a->h<=360);
    assert(a->x>=80&&a->tw&&a->tw<=64&&a->th&&a->th<=64);
    assert(src>=RR_ATLAS_BASE&&src+a->tw*a->th*4<=RR_CELL_END);
    assert((add&0xc0000000)!=0);affines++;
}
int main(void){
    uint64_t seed=0x79b431e54323ULL;
    for(unsigned i=0;i<10000;i++){
        seed=seed*6364136223846793005ULL+1;
        uint64_t a=seed&0x001fffffffffffffULL;
        uint64_t b=i%3==0?((uint64_t)(i%2047+1)<<48):i%3==1?(1ULL<<(i%62)):(seed>>1)|1;
        uint64_t expected=(uint64_t)((((unsigned __int128)a<<48)+(b>>1))/b);
        assert((uint64_t)rr_fix_div((int64_t)a,(int64_t)b)==expected);
        rr_u128v n={seed,seed^0xa72b47};
        assert(rr_u128_div64(n,b,0)==(uint64_t)((((unsigned __int128)n.hi<<64)|n.lo)/b));
    }
    host_map();rr_fb=FB0;
    assert(rr_game_main()==0);assert(modes_seen==15&&moves==160&&affines>10000);
    for(unsigned i=0;i<4;i++)assert(seen[i]==40*CASE_FRAMES);
    /* Fast crossing, stationary impact, a near miss and same-color absorption. */
    mode=0;player_init(0);ship.x=ship.y=ship.invCnt=0;lives=2;
    Foe fe={0};fe.px=-2000;fe.x=2000;
    assert(player_foe_hit(&fe)==1&&lives==1);
    ship.invCnt=0;fe.px=fe.x=0;
    assert(player_foe_hit(&fe)==1&&lives==0);
    ship.invCnt=0;fe.py=fe.y=4000;
    assert(player_foe_hit(&fe)==0&&lives==0);
    mode=2;player_init(2);ship.x=ship.y=ship.invCnt=0;lives=2;fe.py=fe.y=0;
    assert(player_foe_hit(&fe)==1&&lives==2&&ship.absEng==1);
    printf("rRootage: 160 stage/mode combinations, held movement, %u checked DMA transforms PASS\n",affines);
    return 0;
}
