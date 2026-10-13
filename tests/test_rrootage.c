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
/* FNV-1a over every emitted primitive: lets the legacy and FPU line-math
   variants be compared command-for-command (see RR_LEGACY_LINEMATH). */
static uint64_t desc_hash=1469598103934665603ULL;
static uint64_t desc_ops;
static void dh(uint64_t v){desc_hash=(desc_hash^v)*1099511628211ULL;desc_ops++;}
/* Diagnostics the board adapter reports; the host model has no command ring. */
uint32_t ring_flushes,ring_stalls,ring_flush_ticks;
uint32_t ring_sw_slots=64u,ring_publish=16u;
int telemetry_begin(void){return 1;}   /* host: no UART, report straight through */
void telemetry_end(void){}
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
        if(!phase){
            if(test&&test<=160)
                printf("stage %u mode %u hash %016llx ops %llu\n",test%40,test/40,
                       (unsigned long long)desc_hash,(unsigned long long)desc_ops);
            rr_test_stage(test%40,test/40);last_x=ship.x;
        }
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
    dh(fb);dh(x);dh(y);dh(w);dh(h);dh(c);
}
void blit_affine(uint32_t src,uint32_t fb,const Affine* a,uint32_t tint,uint32_t add){
    (void)tint;assert(fb!=host_front);assert(a->w&&a->h&&a->x+a->w<=560&&a->y+a->h<=360);
    assert(a->x>=80&&a->tw&&a->tw<=64&&a->th&&a->th<=64);
    assert(src>=RR_ATLAS_BASE&&src+a->tw*a->th*4<=RR_CELL_END);
    assert((add&0xc0000000)!=0);affines++;
    dh(src);dh(fb);dh(a->x);dh(a->y);dh(a->w);dh(a->h);dh((uint32_t)a->u);dh((uint32_t)a->v);
    dh((uint32_t)a->du);dh((uint32_t)a->dv);dh((uint32_t)a->ru);dh((uint32_t)a->rv);
    dh((uint32_t)a->tw);dh((uint32_t)a->th);dh(tint);dh(add);
}
/* The adapter now submits affine primitives through the scalar entry point;
   hash exactly the same 16 values so the command stream stays comparable. */
void blit_affine_scalars(uint32_t src,uint32_t fb,uint32_t x,uint32_t y,uint32_t w,uint32_t h,
                         int32_t u,int32_t v,int32_t du,int32_t dv,int32_t ru,int32_t rv,
                         uint32_t twth,uint32_t tint,uint32_t add){
    uint32_t tw=twth&0xffffu,th=twth>>16;
    assert(fb!=host_front);assert(w&&h&&x+w<=560&&y+h<=360);
    assert(x>=80&&tw&&tw<=64&&th&&th<=64);
    assert(src>=RR_ATLAS_BASE&&src+tw*th*4<=RR_CELL_END);
    assert((add&0xc0000000)!=0);affines++;
    dh(src);dh(fb);dh(x);dh(y);dh(w);dh(h);dh((uint32_t)u);dh((uint32_t)v);
    dh((uint32_t)du);dh((uint32_t)dv);dh((uint32_t)ru);dh((uint32_t)rv);
    dh(tw);dh(th);dh(tint);dh(add);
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
    printf("desc_hash=%016llx ops=%llu\n",(unsigned long long)desc_hash,(unsigned long long)desc_ops);
    /* RRBD 动态印证：宿主把全部 160 stage/mode 跑一遍，直方图若超出静态上界
     * （ref ≤2、repeat ≤2、nn ≤4，见 tools/bml_stack_static.py）就是静态模型漏了路径。 */
    {   extern uint32_t g_bml_hist_refd[],g_bml_hist_repd[],g_bml_hist_nn[];
        extern uint32_t g_bml_ref_mx,g_bml_rep_mx,g_bml_nn_mx,g_bml_pid_over;
        assert(g_bml_ref_mx<=2&&g_bml_rep_mx<=2&&g_bml_nn_mx<=4);
        printf("RRBD refmx=%u repmx=%u nnmx=%u over=%u"
               " rd=[%u %u %u] rp=[%u %u %u] nn=[%u %u %u %u %u]\n",
               g_bml_ref_mx,g_bml_rep_mx,g_bml_nn_mx,g_bml_pid_over,
               g_bml_hist_refd[0],g_bml_hist_refd[1],g_bml_hist_refd[2],
               g_bml_hist_repd[0],g_bml_hist_repd[1],g_bml_hist_repd[2],
               g_bml_hist_nn[0],g_bml_hist_nn[1],g_bml_hist_nn[2],g_bml_hist_nn[3],
               g_bml_hist_nn[4]);
    }
    return 0;
}
