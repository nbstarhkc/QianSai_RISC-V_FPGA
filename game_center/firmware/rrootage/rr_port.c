/* Main-engine adapter; no branch MMIO, frame scheduler or CPU pixel renderer. */
#include "game.h"
#include "gc_common.h"
#include "rr_board.h"
#include "rr_bench.h"
#include "atlas_table.h"
#include "barrage_table.h"
#include "rr_fastmath.h"   /* 诊断：量 fsqrt.d 与整数开方的实际周期 */
#include "letter_sim.h"    /* 演示模式叠加：FPS/DEMO 点阵字 */
#include <string.h>

/* 演示模式：手柄 Y 或串口 'i' 切换。开着时 rr_loop 每帧钉自机无敌、把
   nowait 置 1（关掉"活弹 >180 就把逻辑间隔爬向 32ms"的原版降速），
   并在屏幕右上角叠加 FPS/DEMO。默认 0，不动正常玩法。 */
uint32_t g_demo = 0u;
/* dump 调试：g_frame_no 每帧自增（确定性，用于两条构建按帧号对齐）；'z' 置 g_dump_req 让下一次绘制打印全部弹的字段 */
uint32_t g_frame_no = 0u; uint32_t g_dump_req = 0u;uint32_t g_agg_n = 0u; int32_t g_agg[8] = {0,0,0,0,0,0,0,0};
uint32_t g_logic_no = 0u;
static uint32_t demo_fps = 0u, demo_frames = 0u, demo_t0 = 0u;   /* 叠加用的自算帧率 */

Blit2 blit2;
uint32_t blit2_ext_features=1;
static uint32_t rr_fb,rr_start,rr_cells;
static unsigned arena_used;
static uint8_t arena[10u*1024u*1024u] __attribute__((aligned(16)));
static uint8_t barrage[RR_BARRAGE_BLOB_SIZE] __attribute__((aligned(8)));
static uint32_t bg_params[24];
extern uint32_t g_sec[16];
extern uint32_t g_stall[16];
extern uint32_t g_sec_max[16];
extern uint32_t g_frame_max, g_n_cmd_max, g_n_frag_max;
extern uint32_t g_loop[4];
extern int d2_cmd_count(void);          /* draw2_sim.c: descriptors emitted this frame */
extern long d2_bbox_pixels(void);       /* draw2_sim.c: summed command bounding boxes */
/* Cost ladder for the descriptor path (see rr_board.h). */
int rr_diag_stage;
int rr_diag_nomap;   /* diag: skip the 640x480->480x360 map (measurement only) */
static uint32_t ladder_desc[16][20]
    __attribute__((section(".ddr_bss"),aligned(64)));
/* Paired A/B: alternate the diagnostic mode every rendered frame and keep two
   independent section accumulators, so slow game phases cannot bias one arm. */
int rr_diag_ab=-1;
static const uint8_t ab_pairs[][2]={{0,1},{0,2},{0,3},{0,5}};
static const char* const ab_names[]={"real/map","real/stores","real/probe","real/nosplit"};
static uint32_t ab_sum[2][16],ab_n[2],ab_parity;
static uint32_t ab_prev[16];
static uint32_t rr_frame_sec0[16];
static uint32_t rr_nfrag0;
extern uint32_t g_n_fragdraw2;
static void rr_diag_apply(int mode){
    rr_diag_mode=mode;
    rr_diag_stage=(mode==1)?1:(mode==2)?2:0;
    rr_diag_prof=(mode==3);
    rr_diag_nosplit=(mode==5);
}
/* 'c' memory-latency probe: same 64-byte working set in the three states the
   rRootage path touches (high-DDR CPU scratch, application DDR, on-chip RAM). */
static void rr_membench(void){
    static volatile uint32_t scratch[16] __attribute__((section(".ddr_bss"),aligned(64)));
    volatile uint32_t* regions[3]={(volatile uint32_t*)(uintptr_t)0x02a40000u,
                                   (volatile uint32_t*)scratch,
                                   (volatile uint32_t*)(uintptr_t)0xf9004c00u};
    const char* names[3]={"gcram ","ddrbss","ocr   "};
    uint32_t t0,t1,usum=0;
    for(int r=0;r<3;r++){
        volatile uint32_t* p=regions[r];
        uint32_t sum=0,c;
        for(int i=0;i<16;i++)p[i]=(uint32_t)i;
        t0=tick();
        for(int i=0;i<4000;i++)sum+=p[i&15];
        t1=tick();c=(t1-t0)/4000u;
        rr_printf("[rr] membench %s read=%u cyc/op sum=%u\n",names[r],c,sum);
        t0=tick();
        for(int i=0;i<4000;i++)p[i&15]+=1u;
        t1=tick();c=(t1-t0)/4000u;
        rr_printf("[rr] membench %s write=%u cyc/op\n",names[r],c);
    }
    /* Peripheral reads in the same units (10 ns ticks): the command ring's
       back-pressure loop and every section timer depend on these. */
    {   /* 冷访问：64 KiB 数组、步长 64 B —— 每次都是新 cache line，量的是
           D-cache miss 的真实代价（碎片路径每帧几百次随机访问）。 */
        static uint32_t cold[16384] __attribute__((section(".gcram"),aligned(64)));
        uint32_t sum=0,c,t0,t1;
        for(int i=0;i<16384;i++)cold[i]=(uint32_t)i;
        t0=tick();
        for(int i=0;i<4000;i++)sum+=cold[(i*16)&16383];
        t1=tick();c=(t1-t0)/4000u;
        rr_printf("[rr] membench cold64 walk=%u cyc/op sum=%u\n",c,sum);
        /* 工作集大小扫描：4 KiB 正好是 D-cache 容量（1 路），8 KiB 就是 2 倍。
           这条曲线决定"放大 D-cache"值不值得做 IP 重生成。 */
        {
            const unsigned sizes[4]={64u,4096u,8192u,32768u};
            const char* nm[4]={"64B","4KiB","8KiB","32KiB"};
            volatile uint32_t* vc=cold;   /* volatile: 防止编译器把访问消掉 */
            for(int s=0;s<4;s++){
                unsigned n=sizes[s]/4u;
                t0=tick();
                for(int i=0;i<4000;i++)sum+=vc[(unsigned)(i*16u)%n];
                t1=tick();c=(t1-t0)/4000u;
                rr_printf("[rr] membench walk %s=%u cyc/op\n",nm[s],c);
            }
        }
        usum+=sum;
    }
    t0=tick();
    for(int i=0;i<1000;i++)usum+=B(0x60);
    t1=tick();
    rr_printf("[rr] membench blit060 read=%u ticks/op\n",(t1-t0)/1000u);
    t0=tick();
    for(int i=0;i<1000;i++)usum+=B(0x64);
    t1=tick();
    rr_printf("[rr] membench blit064 read=%u ticks/op\n",(t1-t0)/1000u);
    t0=tick();
    for(int i=0;i<1000;i++)usum+=REG(SYSTEM_CLINT_CTRL+0xbff8u);
    t1=tick();
    rr_printf("[rr] membench clint read=%u ticks/op\n",(t1-t0)/1000u);
    t0=tick();
    for(int i=0;i<1000;i++)usum+=U(4);
    t1=tick();
    rr_printf("[rr] membench uartsts read=%u ticks/op\n",(t1-t0)/1000u);
    (void)usum;
}

/* 'n' drop every descriptor, 'm' submit probe, 'j' cost-ladder step,
   'o' one segment per line, 'b' cycle the paired A/B pair. */
static void rr_pushbench(void);
void rr_diag_key(char c){
    switch(c){
    case 'c': rr_membench(); break;
    case 'v': rr_pushbench(); break;
    /* 'g' cycles the software ring depth: 64 -> 32 -> 16 -> 8 -> 64. Safe A/B
       for how much the remaining ring back-pressure actually costs.
       NOTE: diagnostic keys must avoid gc_poll's mapped characters
       (a d w s f j k x space q p %), otherwise the key also acts as game input. */
    case 'g':
        ring_sw_slots = ring_sw_slots==64u?32u : ring_sw_slots==32u?16u :
                        ring_sw_slots==16u?8u : 64u;
        rr_printf("[rr] ring_sw_slots=%u\n",ring_sw_slots);
        break;
    /* 'e' cycles the tail-publish batch: 16 -> 8 -> 4 -> 32 -> 64 -> 16. */
    case 'e':
        ring_publish = ring_publish==16u?8u : ring_publish==8u?4u :
                       ring_publish==4u?32u : ring_publish==32u?64u : 16u;
        rr_printf("[rr] ring_publish=%u\n",ring_publish);
        break;
    case 'n': rr_diag_nopush^=1; rr_printf("[rr] nopush=%d\n",rr_diag_nopush); break;
    case 'm': rr_diag_prof^=1;   rr_printf("[rr] submitprobe=%d\n",rr_diag_prof); break;
    /* '9' 精灵缩放探针（面积 1/4）；'0' 抽画探针（只画 1/4 的弹）。 */
    /* '7' 探针 C：只提交不读数组，判别分散读还是提交。 */
    /* '6' 跳过 65536/sc；'5' 跳过 size/nominal。只用于测量。 */
    /* '3' 跳过环 store。 */
    /* '4' 打印环写(4 store)累计拍数：判定 DDR 写是不是罪魁。 */
    /* '1' 打印环槽获取耗时（判定 CPU 是否在等引擎）。 */
    /* '8' 打印环提交耗时（判定引擎背压）。 */
    /* '2' 探针 E：角度改 0（跳过 get_deg）；'p' 打印 get_deg 耗时。 */
    case '2': { extern int g_probe_noang; g_probe_noang ^= 1;
                rr_printf("[rr] probe_noang=%d\n", g_probe_noang); } break;
    /* 'w' 打印逐颗取数块耗时（含 get_deg；扣掉 'p' 的数即纯取数）。 */
    /* 'w' 打印两趟绘制（fill/emit）与 get_deg 的累计拍数、记录数、回退数。 */
    case 'w': { extern uint32_t g_probe_t_fill, g_probe_t_emit, g_probe_nfill, g_probe_nfall;
                extern uint32_t g_probe_t_deg, g_probe_t_degn, g_probe_t_mw;
                rr_printf("[rr] fill=%u mw=%u deg=%u emit=%u n=%u fall=%u\n", g_probe_t_fill, g_probe_t_mw, g_probe_t_deg, g_probe_t_emit, g_probe_nfill, g_probe_nfall);
                g_probe_t_fill = g_probe_t_emit = g_probe_t_mw = 0; g_probe_nfill = g_probe_nfall = 0;
                g_probe_t_deg = g_probe_t_degn = 0; } break;
    case 'x': { extern int g_probe_seq; g_probe_seq ^= 1;
                rr_printf("[rr] probe_seq=%d\n", g_probe_seq); } break;
    case 'p': { extern uint32_t g_probe_t_deg, g_probe_t_degn;
                rr_printf("[rr] get_deg ticks=%u n=%u\n", g_probe_t_deg, g_probe_t_degn);
                g_probe_t_deg = g_probe_t_degn = 0; } break;
    case '8': { extern uint32_t g_probe_t_commit, g_probe_t_commitn;
                rr_printf("[rr] ring_commit ticks=%u n=%u\n", g_probe_t_commit, g_probe_t_commitn);
                g_probe_t_commit = g_probe_t_commitn = 0; } break;
    case '1': { extern uint32_t g_probe_t_slot, g_probe_t_slotn;
                rr_printf("[rr] ring_slot ticks=%u n=%u\n", g_probe_t_slot, g_probe_t_slotn);
                g_probe_t_slot = g_probe_t_slotn = 0; } break;
    case '4': { extern uint32_t g_probe_t_store, g_probe_t_n;
                rr_printf("[rr] ring_store ticks=%u n=%u\n", g_probe_t_store, g_probe_t_n);
                g_probe_t_store = g_probe_t_n = 0; } break;
    case '3': { extern int g_probe_nostore; g_probe_nostore ^= 1;
                rr_printf("[rr] probe_nostore=%d\n", g_probe_nostore); } break;
    case '6': { extern int g_probe_nodiv1; g_probe_nodiv1 ^= 1;
                rr_printf("[rr] probe_nodiv1=%d\n", g_probe_nodiv1); } break;
    case '5': { extern int g_probe_nodiv2; g_probe_nodiv2 ^= 1;
                rr_printf("[rr] probe_nodiv2=%d\n", g_probe_nodiv2); } break;
    case '7': { extern int g_probe_noread; g_probe_noread ^= 1;
                rr_printf("[rr] probe_noread=%d\n", g_probe_noread); } break;
    case '9': { extern float g_probe_scale; g_probe_scale = (g_probe_scale > 0.9f) ? 0.5f : 1.0f;
                rr_printf("[rr] probe_scale=%d\n", (int)(g_probe_scale*100)); } break;
    case '0': { extern int g_probe_draw; g_probe_draw = (g_probe_draw == 1) ? 4 : 1;
                rr_printf("[rr] probe_draw=%d\n", g_probe_draw); } break;
#ifdef RR_SOA
    /* 'f' 相位跳过：0 全画 / 1 不画 boss / 2 不画碎片 / 3 不画弹 / 4 不画背景（只用于测量）。 */
    case 'f': { extern int g_probe_skip; g_probe_skip = (g_probe_skip + 1) % 5;
                rr_printf("[rr] skip=%d\n", g_probe_skip); } break;
#endif
    case 'j': rr_diag_stage=(rr_diag_stage+1)%3; rr_printf("[rr] stage=%d\n",rr_diag_stage); break;
    /* 'l' 循环 bench 风暴规模（1..12 个电池），用于扫弹数-帧时曲线。 */
    case 'l': { extern int bench_nbat; bench_nbat = bench_nbat>=12 ? 1 : bench_nbat+1;
                rr_printf("[rr] bench_nbat=%d\n",bench_nbat); } break;
    case 'o': rr_diag_nosplit^=1; rr_printf("[rr] nosplit=%d\n",rr_diag_nosplit); break;
    /* 't' A/Bs the RTL dual sampler (flag13) inside one boot. */
    case 't': dual_sample^=1u; rr_printf("[rr] dual_sample=%u\n",dual_sample); break;
    /* 'i' 演示模式（和手柄 Y 同一个开关；串口入口便于无手柄时切换与自测）。 */
    case 'i': g_demo^=1u; rr_printf("[rr] demo=%u\n",g_demo); break;
    case 'z': { extern uint32_t g_dump_req; g_dump_req=1u; } break;   /* dump 本帧所有已绘制弹 */
    case 'y': rr_bench_stop(); break;
#ifdef RR_SOA
    case 'u': { extern uint32_t g_selftest; g_selftest = (g_selftest + 1u) % 3u; rr_printf("[rr] selftest=%u\n", g_selftest); } break;
#endif
    case 'b':
        rr_diag_ab++;
        if(rr_diag_ab>=(int)(sizeof(ab_pairs)/sizeof(ab_pairs[0])))rr_diag_ab=-1;
        if(rr_diag_ab<0){rr_diag_apply(0);rr_printf("[rr] ab=off\n");}
        else rr_printf("[rr] ab=%d %s\n",rr_diag_ab,ab_names[rr_diag_ab]);
        break;
    default: break;
    }
}
static uint32_t rr_engine_start,rr_ring_start;
/* Only libm needs errno; avoid linking newlib's FILE/reentrancy state. */
int* __errno(void){static int value;return &value;}
#ifdef RR_HOST_TEST
/* 't' 键的 A/B 开关。板端定义在 firmware/hw.c（它会把它并进 cfg_flags 的
 * flag13），宿主测试不链接那个文件，所以这里补一个定义：宿主侧没有 RTL，
 * 这个值只被 rr_diag_key 存取，不影响仿真出的命令流。 */
uint32_t dual_sample = 1u;
#endif
extern int foe_load_barrage_mem(const uint8_t*,int);
extern const uint8_t _binary_rr_atlas_z_bin_start[],_binary_rr_atlas_z_bin_end[];
extern const uint8_t _binary_rr_barrage_z_bin_start[],_binary_rr_barrage_z_bin_end[];

void* rr_arena_alloc(uint32_t bytes,uint32_t align){
    if(!align)align=1;
    unsigned pos=(arena_used+align-1)&~(align-1);
    if(pos>sizeof(arena)||bytes>sizeof(arena)-pos)rr_exit(1);
    arena_used=pos+bytes;return arena+pos;
}
uint32_t blit2_alloc(uint32_t bytes){
    uint32_t pos=(rr_cells+3)&~3u;
    if(pos>RR_CELL_END-256||bytes>RR_CELL_END-256-pos)rr_exit(2);
    rr_cells=pos+bytes;return pos;
}
uint8_t* blit2_ddr(void){return (uint8_t*)(uintptr_t)DDR_BASE;}
uint32_t blit2_fb(int which){(void)which;return rr_fb;}
uint32_t blit2_hal_tick(void){return tick();}
uint32_t blit2_ring_bg_params(void){return (uint32_t)(uintptr_t)bg_params;}
void blit2_init(void){rr_cells=RR_ALLOC_BASE;arena_used=0;memset(&blit2,0,sizeof(blit2));}
int rr_barrage_count(void){return RR_BARRAGE_COUNT;}
int rr_assets_load(void){
    if(gc_inflate(_binary_rr_atlas_z_bin_start,(uint32_t)(_binary_rr_atlas_z_bin_end-_binary_rr_atlas_z_bin_start),
        (void*)(uintptr_t)RR_ATLAS_BASE,RR_ATLAS_BLOB_SIZE,0)!=RR_ATLAS_BLOB_SIZE)return -1;
    if(gc_inflate(_binary_rr_barrage_z_bin_start,(uint32_t)(_binary_rr_barrage_z_bin_end-_binary_rr_barrage_z_bin_start),
        barrage,sizeof(barrage),0)!=sizeof(barrage))return -1;
    d2_init_mem(g_rr_atlas,RR_ATLAS_CELLS,RR_ATLAS_BASE);
    for(unsigned i=0;i<RR_BARRAGE_COUNT;i++)
        if(foe_load_barrage_mem(barrage+g_rr_barrage[i].off,(int)g_rr_barrage[i].len)<0)return -1;
    /* All CPU writes to cached textures precede the first DMA command. */
    sync_cache();blit_textures_changed();return 0;
}
int foe_load_barrage(const char* path){
    /* Full directory + stem avoids duplicate names in different modes. */
    for(unsigned i=0;i<RR_BARRAGE_COUNT;i++){
        char wanted[160];rr_snprintf(wanted,sizeof(wanted),"%s/%s",g_rr_barrage[i].mode,g_rr_barrage[i].name);
        size_t n=strlen(wanted);if(n>=4)memcpy(wanted+n-4,".bml",5);
        size_t p=strlen(path);
        if(p>=n&&!strcmp(path+p-n,wanted))return foe_load_barrage_mem(barrage+g_rr_barrage[i].off,g_rr_barrage[i].len);
    }
    return -1;
}

/* Pixel boundaries use one rational scale for both axes. No vertical crop,
 * no stretching: 640x480 -> 480x360 centred in the 640x360 scanout. */
/* Exact signed n/3 for a 32-bit numerator. GCC could not strength-reduce the
   64-bit `/3` in this adapter, so every affine command made six calls into
   libgcc's __divdi3 (a 32-iteration software loop): the pushbench measured
   2 311 ticks/command for the matrix adaptation alone. The products here
   (s16.16 coefficient x pixel delta) stay inside int32, and the range check
   keeps the 64-bit path for anything unexpected. Verified exact against C
   truncating division over 200 000 random 32-bit values. */
static inline __attribute__((always_inline)) int32_t rr_div3(int64_t n){
    if(n>=(int64_t)-2147483647-1&&n<=(int64_t)2147483647){
        int32_t q=(int32_t)(((int64_t)(int32_t)n*0x55555556ll)>>32);
        return q+(int32_t)((uint32_t)q>>31);
    }
    return (int32_t)(n/3);
}
static int scale_edge(int p){return (p*3+3)/4;}
/* Same edge mapping the descriptor path applies; the CPU rect painter uses it
   so deferred solid rects land on exactly the pixels op1 would have written. */
void rr_map_box(int x0,int y0,int w,int h,int* mx,int* my,int* mw,int* mh){
    int x=80+scale_edge(x0),y=scale_edge(y0);
    int x1=80+scale_edge(x0+w),y1=scale_edge(y0+h);
    *mx=x;*my=y;*mw=x1-x;*mh=y1-y;
}
static int map_rect(const uint32_t* d,Affine* a,int* vx,int* vy){
    uint32_t off=d[2]-rr_fb;
    if(d[2]<rr_fb||off>=FB_BYTES||d[6]!=FB_STRIDE)rr_exit(3);
    *vy=(int)(off/FB_STRIDE);*vx=(int)((off%FB_STRIDE)/4);
    int x=80+scale_edge(*vx),y=scale_edge(*vy);
    int x1=80+scale_edge(*vx+(int)d[3]),y1=scale_edge(*vy+(int)d[4]);
    if(x<80||x1>560||y<0||y1>360)rr_exit(4);
    a->x=(uint16_t)x;a->y=(uint16_t)y;a->w=(uint16_t)(x1-x);a->h=(uint16_t)(y1-y);
    return a->w&&a->h;
}
static inline __attribute__((always_inline)) int32_t scale_step(uint32_t q){
    return rr_div3((int64_t)(int32_t)q*4);
}
static void map_matrix(Affine* a,const uint32_t* d,int x,int y){
    int dx=((int)a->x-80)*4-x*3,dy=(int)a->y*4-y*3;
    a->u=(int32_t)((uint32_t)d[14]+(uint32_t)rr_div3((int64_t)(int32_t)d[10]*dx+(int64_t)(int32_t)d[11]*dy));
    a->v=(int32_t)((uint32_t)d[15]+(uint32_t)rr_div3((int64_t)(int32_t)d[12]*dx+(int64_t)(int32_t)d[13]*dy));
    a->du=scale_step(d[10]);a->ru=scale_step(d[11]);
    a->dv=scale_step(d[12]);a->rv=scale_step(d[13]);
    a->tw=(uint16_t)d[16];a->th=(uint16_t)d[17];
}
static void grid_submit(const uint32_t* d){
    /* The original BG3 order is keyed overwrite, not additive. Keep three
     * layers, including the half-pixel line width after the uniform scale. */
    fill_rect(rr_fb,0,0,640,360,d[7]);
    unsigned uh=(d[10]*4u+1)/3,vh=(d[13]*4u+1)/3;
    if(uh>65535||vh>65535)rr_exit(5);
    for(unsigned p=0;p<3;p++){
        const uint32_t* t=bg_params+p*8;
        if(!(t[7]&1)||t[6]==d[7])continue;
        uint32_t addr=RR_CELL_END-32+p*8;
        /* The colors are constant for this launch; avoid dirtying a texture
         * after a cached copy has been used. They are installed at frame 0. */
        Affine a={0};uint32_t q[20]={0};
        q[2]=rr_fb+d[8]*4;q[3]=d[16];q[4]=480;q[6]=2560;
        memcpy(q+10,t,6*4);q[16]=2;q[17]=1;
        int x,y;if(!map_rect(q,&a,&x,&y))continue;map_matrix(&a,q,x,y);
        blit_affine(addr,rr_fb,&a,(vh<<16)|uh,0x40000000u);
    }
}
/* 'v' submission microbenchmark: one fixed 16x16 affine descriptor, timed over
   N commands with only two timer reads. Ladder: 1 = map math only, 2 = plus the
   20 descriptor stores into the scratch ring, 0 = the real ring (adds the APB
   doorbell, cache publishes and engine back-pressure). */
static void rr_pushbench(void){
    uint32_t desc[20]={
        BL2_AFFINE,RR_ATLAS_BASE,rr_fb,16,16,64,FB_STRIDE,0,0,255,
        0x10000,0,0,0x10000,0,0,16,16,AF_ADD,8};
    /* Same arithmetic as map_rect+map_matrix with everything in locals: tells
       apart "the math costs this much" from "the memory traffic costs this". */
    {
        int32_t m0=0x10000,m1=0,m2=0,m3=0x10000,acc=0;
        uint32_t t0=tick();
        for(int i=0;i<2000;i++){
            int32_t dx=(i&1023)-512,dy=(i&511)-256;
            int32_t u=rr_div3((int64_t)m0*dx+(int64_t)m1*dy);
            int32_t v=rr_div3((int64_t)m2*dx+(int64_t)m3*dy);
            int32_t du=rr_div3((int64_t)m0*4),ru=rr_div3((int64_t)m1*4);
            int32_t dv=rr_div3((int64_t)m2*4),rv=rr_div3((int64_t)m3*4);
            acc+=u+v+du+ru+dv+rv;
        }
        uint32_t t1=tick();
        rr_printf("[rr] pushbench mapmath %u ticks/op (acc=%d)\n",(t1-t0)/2000u,(int)acc);
    }
    /* Identical functions, but the descriptor and the Affine live in .ddr_bss
       instead of on the OCR stack. */
    {
        static uint32_t sdesc[20] __attribute__((section(".ddr_bss"),aligned(64)));
        static Affine saff __attribute__((section(".ddr_bss"),aligned(64)));
        for(int i=0;i<20;i++)sdesc[i]=desc[i];
        uint32_t t0=tick();
        for(int i=0;i<2000;i++){int x,y;if(map_rect(sdesc,&saff,&x,&y))map_matrix(&saff,sdesc,x,y);}
        uint32_t t1=tick();
        rr_printf("[rr] pushbench mapddr %u ticks/op\n",(t1-t0)/2000u);
    }
    /* CPU throughput calibration: how many ticks does this core spend per
       simple ALU operation? Decides whether the map path is instruction-bound
       or stall-bound. */
    {
        volatile uint32_t sink;
        uint32_t t0,t1,v=1;
        t0=tick();
        for(int i=0;i<2000;i++)v=v*1664525u+1013904223u;      /* dependent chain */
        t1=tick();
        rr_printf("[rr] pushbench alu_dep %u ticks/op\n",(t1-t0)/2000u);
        uint32_t a=1,b=2,c=3,d=4;
        t0=tick();
        for(int i=0;i<2000;i++){a++;b++;c++;d++;a^=1u;b^=1u;c^=1u;d^=1u;}
        t1=tick();
        rr_printf("[rr] pushbench alu_ilp %u ticks/op\n",(t1-t0)/2000u);
        sink=v+a+b+c+d; (void)sink;
    }
    /* FPU vs integer op costs: the line path replaced __divdi3 + a bit-serial
       isqrt with fsqrt.d/fdiv.d. If the FPU is emulated (or slow), this shows it
       immediately, together with the Q16.48 -> float conversions the fragment
       loop does four times per fragment. */
    {
        volatile double vd=1.5;
        double xd=3.25, yd=1.75;
        uint32_t t0,t1;
        volatile int32_t sink2=0;
        t0=tick();
        for(int i=0;i<2000;i++){ vd=xd/yd; xd=vd+(double)(i&7); }
        t1=tick();
        rr_printf("[rr] bench fdiv.d %u ticks/op\n",(t1-t0)/2000u);
        xd=1.5;
        t0=tick();
        for(int i=0;i<2000;i++){ vd=d2_sqrt_d(xd+(double)(i&7)); }
        t1=tick();
        rr_printf("[rr] bench fsqrt.d %u ticks/op\n",(t1-t0)/2000u);
        t0=tick();
        for(int i=0;i<2000;i++){ vd=xd*yd; xd=vd+(double)(i&7); }
        t1=tick();
        rr_printf("[rr] bench fmul.d %u ticks/op\n",(t1-t0)/2000u);
        {
            volatile int32_t vi=0;
            t0=tick();
            for(int i=0;i<2000;i++){ vi=(int32_t)(xd+(double)i); }
            t1=tick();
            rr_printf("[rr] bench fcvt.w.d %u ticks/op\n",(t1-t0)/2000u);
            sink2=vi;
        }
        {
            volatile float vf=0.0f;
            int64_t q=123456789012345LL;
            t0=tick();
            for(int i=0;i<2000;i++){ vf=(float)(q+i); }
            t1=tick();
            rr_printf("[rr] bench i64->f32 %u ticks/op\n",(t1-t0)/2000u);
            sink2=(int32_t)vf;
        }
        {
            volatile uint64_t vs=0;
            t0=tick();
            for(int i=0;i<2000;i++){ vs=rr_isqrt64_ref((uint64_t)(1234567890123LL+i)); }
            t1=tick();
            rr_printf("[rr] bench isqrt64_int %u ticks/op\n",(t1-t0)/2000u);
            sink2=(int32_t)vs;
        }
        {
            volatile int64_t vq=0;
            int64_t n=123456789012345LL;
            int32_t dd2=2531485;
            t0=tick();
            for(int i=0;i<2000;i++){ vq=n/(dd2+(i&7)); }
            t1=tick();
            rr_printf("[rr] bench i64/i32 div %u ticks/op\n",(t1-t0)/2000u);
            sink2=(int32_t)vq;
        }
        sink2=(int32_t)vd;
        (void)sink2;
    }
    for(int stage=3;stage>=1;stage--){
        rr_diag_stage=stage;
        uint32_t t0=tick();
        for(int i=0;i<2000;i++)blit2_desc_write(i,desc);
        uint32_t t1=tick();
        rr_printf("[rr] pushbench stage=%d %u ticks/op\n",stage,(t1-t0)/2000u);
    }
    /* 爆炸帧的碎片路径：一次 d2_frag 的完整成本（几何+包围盒+描述符构造，
       不含引擎提交）。同时给出只算几何（stage=1）的对照。 */
    {
        extern void d2_frag(float,float,float,float,int,int,int,int,int,int,int,int);
        extern uint32_t g_n_qd;
        uint32_t t0,t1;int nop=rr_diag_nopush;
        rr_diag_nopush=1;
        t0=tick();
        for(int i=0;i<2000;i++)d2_frag((float)((i&255)-128),(float)((i&127)-64),0.0f,0.25f,
                                       255,255,255,255,(i*7)&1023,0,0,i&1);
        t1=tick();
        rr_printf("[rr] bench d2_frag(cull) %u ticks/op\n",(t1-t0)/2000u);
        {   /* 屏内坐标：真正走完线段几何 + 包围盒 + 描述符构造 */
            int c0=d2_cmd_count();
            t0=tick();
            for(int i=0;i<2000;i++)d2_frag((float)((i%17)-8)*0.5f,(float)((i%13)-6)*0.5f,0.0f,
                                           0.25f,255,255,255,255,(i*7)&1023,0,0,i&1);
            t1=tick();
            rr_printf("[rr] bench d2_frag(onscreen) %u ticks/op cmds=%d\n",
                      (t1-t0)/2000u,d2_cmd_count()-c0);
        }
        rr_diag_stage=1;
        t0=tick();
        for(int i=0;i<2000;i++)d2_frag((float)((i&255)-128),(float)((i&127)-64),0.0f,0.25f,
                                       255,255,255,255,(i*7)&1023,0,0,i&1);
        t1=tick();
        rr_printf("[rr] bench d2_frag(maponly) %u ticks/op\n",(t1-t0)/2000u);
        rr_diag_stage=0;rr_diag_nopush=nop;
        (void)g_n_qd;
    }
    rr_diag_stage=0;
    {
        uint32_t t0=tick();
        for(int i=0;i<2000;i++)blit2_desc_write(i,desc);
        blit_fence();
        uint32_t t1=tick();
        rr_printf("[rr] pushbench real    %u ticks/op\n",(t1-t0)/2000u);
    }
}

void blit2_desc_write(int idx,const uint32_t d[20]){
    (void)idx;
    if(rr_diag_stage==3)return;          /* diag: call/loop baseline only */
    if(d[0]==BL2_BG3){if(!rr_diag_stage)grid_submit(d);return;}
    /* Static Affine: every field is written below, and keeping it in cached
       DDR instead of the OCR stack halves the per-command cost. */
    static Affine a __attribute__((section(".ddr_bss"),aligned(64)));
    int x,y;if(!map_rect(d,&a,&x,&y))return;
    if(d[0]==BL2_SOLID){
        if(!rr_diag_stage)fill_rect(rr_fb,a.x,a.y,a.w,a.h,d[7]);
        return;
    }
    if(d[0]!=BL2_AFFINE||d[19]&3u)rr_exit(6);
    map_matrix(&a,d,x,y);
    if(!a.tw||a.tw>64||!a.th||a.th>64||d[18]<3||d[18]>6)rr_exit(7);
    if(rr_diag_stage==2){
        /* Same 80 bytes, same cached DDR region and ring-like set aliasing, but
           no APB doorbell, no whole-cache publish and no engine back-pressure. */
        uint32_t* s=ladder_desc[blit2.desc_count&15];
        for(int i=0;i<20;i++)s[i]=d[i];
        return;
    }
    if(rr_diag_stage==1)return;
    blit_affine(d[1],rr_fb,&a,(d[9]<<24)|0xffffffu,0x80000000u|(d[18]<<24));
}
int blit2_queue_run(void){blit_fence();return (int)blit2.desc_count;}

/* 仿射提交快路径：调用方直接给原始（640x480）字段，映射与环槽写入全在局部
 * 变量里完成 —— 不再经过 20 字描述符数组和 Affine 结构体的两次内存往返。
 * 在这颗核上一次访存约 11 周期，每条命令省下的几十次访问直接换成帧率。
 * 算术与 map_rect/map_matrix/ring_emit_affine 完全同式，输出逐位一致。 */
int rr_submit_affine(uint32_t src,uint32_t dst,uint32_t w,uint32_t h,uint32_t ss,
                     int32_t ia,int32_t ib,int32_t ic,int32_t id,
                     int32_t u0,int32_t v0,uint32_t tw,uint32_t th,
                     uint32_t tint,uint32_t add){
    uint32_t off;
    int vx,vy,x,y,x1,y1,mw,mh;
    if(rr_diag_stage==3)return 0;
    /* 与旧 push_cmd 相同的顺序：先判 nopush 再做映射。这样 'n' 诊断的口径
       （丢弃描述符时不做 map）保持不变。 */
    if(rr_diag_nopush){g_nopush_cmds++;return 0;}
    off=dst-rr_fb;
    if(dst<rr_fb||off>=FB_BYTES||ss!=FB_STRIDE)rr_exit(3);
    vy=(int)(off/FB_STRIDE);vx=(int)((off%FB_STRIDE)/4);
    x=80+scale_edge(vx);y=scale_edge(vy);
    x1=80+scale_edge(vx+(int)w);y1=scale_edge(vy+(int)h);
    if(x<80||x1>560||y<0||y1>360)rr_exit(4);
    mw=x1-x;mh=y1-y;
    if(!mw||!mh)return 0;
    if(rr_diag_stage==1)return 1;
    {
        int dx=(x-80)*4-vx*3,dy=y*4-vy*3;
        int32_t u=(int32_t)((uint32_t)u0+(uint32_t)rr_div3((int64_t)ia*dx+(int64_t)ib*dy));
        int32_t v=(int32_t)((uint32_t)v0+(uint32_t)rr_div3((int64_t)ic*dx+(int64_t)id*dy));
        /* step ratios depend only on the 2x2; cache them across same-angle sprites */
        static int32_t c_ia=1,c_ib=0,c_ic=0,c_id=1,c_du=0,c_ru=0,c_dv=0,c_rv=0;
        int32_t du,ru,dv,rv;
        if(ia!=c_ia||ib!=c_ib||ic!=c_ic||id!=c_id){
            du=rr_div3((int64_t)ia*4);ru=rr_div3((int64_t)ib*4);
            dv=rr_div3((int64_t)ic*4);rv=rr_div3((int64_t)id*4);
            c_ia=ia;c_ib=ib;c_ic=ic;c_id=id;c_du=du;c_ru=ru;c_dv=dv;c_rv=rv;
        }else{du=c_du;ru=c_ru;dv=c_dv;rv=c_rv;}
        if(rr_diag_stage==2){   /* 代价阶梯：只写影子环，不敲门铃 */
            uint32_t* s=ladder_desc[blit2.desc_count&15];
            s[0]=4u;s[1]=src;s[2]=rr_fb+(uint32_t)y*FB_STRIDE+(uint32_t)x*4u;
            s[3]=w;s[4]=h;s[5]=0u;s[6]=FB_STRIDE;s[7]=0u;s[8]=0u;s[9]=0u;s[10]=0u;
            s[11]=(th<<16)|tw;
            s[12]=(uint32_t)u;s[13]=(uint32_t)v;s[14]=(uint32_t)du;s[15]=(uint32_t)dv;
            s[16]=(uint32_t)ru;s[17]=(uint32_t)rv;s[18]=tint;s[19]=add;
            return 1;
        }
        blit_affine_scalars(src,rr_fb,(uint32_t)x,(uint32_t)y,(uint32_t)mw,(uint32_t)mh,
                            u,v,du,dv,ru,rv,(th<<16)|tw,tint,add);
    }
    return 1;
}
#ifdef RR_SOA
void rr_perf_snap1(void);   /* 整帧引擎事件窗口（rr_perf.c，仅 SoA 构建） */
void rr_perf_accum1(void);
#endif
void rr_frame_begin(void){
    /* sec0 snapshot already taken in rr_poll() so logic SECU is inside the
       worst-frame breakdown (it sits between poll and frame_begin). */
    if(rr_diag_ab>=0){
        rr_diag_apply(ab_pairs[rr_diag_ab][ab_parity&1u]);
        for(int i=0;i<16;i++)ab_prev[i]=g_sec[i];
    }
    rr_engine_start=eng_cycles;rr_ring_start=stage_eng[0];
#ifdef RR_SOA
    rr_perf_snap1();
#endif
    /* Grid colors are baked by the branch's d2_bg_tile_make. */
    static int grids_ready;
    if(!grids_ready){
        extern void rr_grid_colors(uint32_t* colors);
        uint32_t colors[3];rr_grid_colors(colors);
        for(unsigned p=0;p<3;p++){REG(RR_CELL_END-32+p*8)=colors[p];REG(RR_CELL_END-28+p*8)=0;}
        sync_cache();blit_textures_changed();grids_ready=1;
    }
    blit_batch_begin();
}
void rr_frame_end(void){
    uint32_t t=tick();
    blit_batch_end();g_sec[7]+=tick()-t;
    t=tick();
    rr_fb=present(rr_fb);g_sec[13]+=tick()-t;
#ifdef RR_SOA
    rr_perf_accum1();
#endif
    g_sec[14]+=eng_cycles-rr_engine_start;g_sec[15]+=stage_eng[0]-rr_ring_start;
    {   /* Snapshot the WORST frame as a whole — independent per-bucket maxes
            come from different frames and hide what the hitch actually was. */
        uint32_t el=tick()-rr_start, i;
        uint32_t nf=g_n_fragdraw2-rr_nfrag0;
        int nc=d2_cmd_count();
        if(el>g_frame_max){
            g_frame_max=el;
            for(i=0;i<16;i++)g_sec_max[i]=g_sec[i]-rr_frame_sec0[i];
            g_n_cmd_max=(uint32_t)nc; g_n_frag_max=nf;
        }
        for(i=0;i<16;i++)rr_frame_sec0[i]=g_sec[i];
    }
    if(rr_diag_ab>=0){
        unsigned par=ab_parity&1u;
        for(int i=0;i<16;i++)ab_sum[par][i]+=g_sec[i]-ab_prev[i];
        ab_n[par]++;ab_parity++;
    }
    {
        uint32_t p=tick();
        while((uint32_t)(tick()-rr_start)<FRAME_CYCLES)uart_service();
        g_loop[3]+=tick()-p;
    }
}
RrInput rr_poll(void){
    rr_start=tick();
    for(unsigned i=0;i<16;i++)rr_frame_sec0[i]=g_sec[i];
    rr_nfrag0=g_n_fragdraw2;
    GcInput in=gc_poll();RrInput r={in.pad,in.rise,in.back,0,in.ch,in.mx,in.my,in.rt,in.lt};
    /* 演示模式切换：手柄 Y（硬件掩码 bit15，gc_common 已映射成 GC_Y）。
       注意别和 gc_poll 的映射字符冲突——手柄位不走 ASCII 通路，安全。 */
    if(in.rise&GC_Y){ g_demo^=1u; rr_printf("[rr] demo=%u\n",g_demo); }
    if(in.hold){gc_hold_for_capture(rr_fb);r.rebase=1;}
    /* The host reads the framebuffer after we return; flush first, or it can
       see dirty lines the CPU has not written back yet. Every other screen
       calls sync_cache() here (firmware/main.c). */
    if(in.grab){present_wait();sync_cache();gc_capture(V(0x10));r.rebase=1;}
    return r;
}
void rr_telemetry(unsigned frame,unsigned logic,int status,int stage,int mode,
                  int x,int y,int shield,int laser,int bullets){
    static uint32_t previous_time,previous_frame;
    static uint32_t prev_ec,prev_sq,prev_line,prev_box,prev_qd,prev_flush,prev_stall,prev_nopush;
    static uint32_t prev_submit,prev_flusht;
    /* The report is queued into the shared async TX ring. Writing it byte by
       byte straight to the UART cost ~43 us per character, i.e. ~28 ms of
       blocking every 60 frames - amortised 458 us/frame, which was the whole
       reason the frame period was 17.13 ms (58 fps) instead of 16.67 ms. If the
       ring still holds the previous report, skip this one and keep the
       accumulators: the next report covers the longer interval. */
    if(!telemetry_begin()) return;
    uint32_t now=tick(),elapsed=now-previous_time;
    unsigned fps=previous_frame&&elapsed?(unsigned)((uint64_t)(frame-previous_frame)*100000000u/elapsed):0;
    unsigned count=frame-previous_frame;
    unsigned nf=count?count:1u;
    extern uint32_t g_n_ec,g_n_sq,g_n_line,g_n_box,g_n_qd;
    uint32_t flush=ring_flushes,stall=ring_stalls,nopush=g_nopush_cmds;
    uint32_t submit=g_t_submit,flusht=ring_flush_ticks;
    previous_frame=frame;previous_time=now;
    rr_printf("RR frame=%u logic=%u status=%d stage=%d mode=%d x=%d y=%d shield=%d laser=%d bullets=%d\n",
              frame,logic,status,stage,mode,x,y,shield,laser,bullets);
    /* Per-frame averages; cmds is the last completed frame's descriptor count. */
    rr_printf("RRD cmds=%u bbox=%u ec=%u sq=%u line=%u box=%u qd=%u flush=%u stall=%u nopush=%u"
              " submit_us=%u flush_us=%u\n",
              d2_cmd_count(),
              (unsigned)d2_bbox_pixels(),
              (g_n_ec-prev_ec)/nf,(g_n_sq-prev_sq)/nf,(g_n_line-prev_line)/nf,
              (g_n_box-prev_box)/nf,(g_n_qd-prev_qd)/nf,
              (flush-prev_flush)/nf,(stall-prev_stall)/nf,(nopush-prev_nopush)/nf,
              (submit-prev_submit)/(100u*nf),(flusht-prev_flusht)/(100u*nf));
    prev_ec=g_n_ec;prev_sq=g_n_sq;prev_line=g_n_line;prev_box=g_n_box;prev_qd=g_n_qd;
    prev_flush=flush;prev_stall=stall;prev_nopush=nopush;
    prev_submit=submit;prev_flusht=flusht;
#ifdef RR_BOSS_PROF
    {
        extern uint32_t g_bp_wing,g_bp_line,g_bp_star,g_bp_core;
        rr_printf("RRP2 boss_prof wing=%u rest=%u\n",
                  (unsigned)(g_bp_wing/(100u*nf)),
                  (unsigned)((g_bp_core-g_bp_wing)/(100u*nf)));
        g_bp_wing=g_bp_line=g_bp_star=g_bp_core=0u;
    }
#endif
#ifdef RR_BULLET_PROF
    {
        extern uint32_t g_t_shape,g_t_angmath,g_t_push;
        rr_printf("RRP2 bullet_prof shape=%u angmath=%u push=%u\n",
                  (unsigned)(g_t_shape/(100u*nf)),(unsigned)(g_t_angmath/(100u*nf)),
                  (unsigned)(g_t_push/(100u*nf)));
        g_t_shape=g_t_angmath=g_t_push=0u;
    }
#endif
#ifdef RR_WIDE_PROF
    {
        extern uint32_t g_rw_mul,g_rw_div,g_rw_udiv,g_rw_isqrt,g_rw_grad;
        rr_printf("RRP2 fixmath mul=%u div=%u u128div=%u isqrt=%u grad=%u\n",
                  g_rw_mul/nf,g_rw_div/nf,g_rw_udiv/nf,g_rw_isqrt/nf,g_rw_grad/nf);
        g_rw_mul=g_rw_div=g_rw_udiv=g_rw_isqrt=g_rw_grad=0u;
    }
    {   /* 所有真正的 Q16.48 乘除（不论 QMTH/软件）+ VM 计数 + VM 占用（CLINT→us） */
        extern uint32_t g_p_lin,g_p_num,g_p_impl,g_p_ref,g_p_fmul,g_p_fdiv,g_t_vm;
        rr_printf("RRP2 vm fmul=%u fdiv=%u lin=%u num=%u impl=%u ref=%u vm_us=%u\n",
                  g_p_fmul/nf,g_p_fdiv/nf,g_p_lin/nf,g_p_num/nf,g_p_impl/nf,g_p_ref/nf,
                  g_t_vm/(100u*nf));
        g_p_fmul=g_p_fdiv=g_p_lin=g_p_num=g_p_impl=g_p_ref=g_t_vm=0u;
    }
#endif
    if(rr_diag_ab>=0){
        rr_printf("ABA pair=%s A=%u B=%u\n",ab_names[rr_diag_ab],
                  ab_pairs[rr_diag_ab][0],ab_pairs[rr_diag_ab][1]);
        for(unsigned par=0;par<2;par++){
            uint32_t n=ab_n[par]?ab_n[par]:1u;
            rr_printf("ABA %c n=%u bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u"
                      " drain=%u upd=%u engine=%u ringwait=%u\n",
                      par?'B':'A',ab_n[par],
                      ab_sum[par][0]/(100u*n),ab_sum[par][1]/(100u*n),ab_sum[par][2]/(100u*n),
                      ab_sum[par][3]/(100u*n),ab_sum[par][4]/(100u*n),ab_sum[par][5]/(100u*n),
                      ab_sum[par][6]/(100u*n),ab_sum[par][7]/(100u*n),
                      (ab_sum[par][8]+ab_sum[par][9]+ab_sum[par][10]+ab_sum[par][11]
                       +ab_sum[par][12])/(100u*n),
                      ab_sum[par][14]/(100u*n),ab_sum[par][15]/(100u*n));
        }
        memset(ab_sum,0,sizeof(ab_sum));memset(ab_n,0,sizeof(ab_n));
    }
    {
        uint32_t sum=0;
        for(unsigned i=0;i<16;i++)sum+=g_sec[i];
        rr_printf("RRL us/frame poll=%u logic=%u render=%u pace=%u sections=%u total=%u\n",
                  g_loop[0]/(100u*count),g_loop[1]/(100u*count),g_loop[2]/(100u*count),
                  g_loop[3]/(100u*count),sum/(100u*count),elapsed/(100u*count));
        memset(g_loop,0,sizeof(g_loop));
    }
    {
        extern uint32_t g_n_fragdraw2;
        rr_printf("RRF us/frame frags=%u (frag section=%u)\n",
                  g_n_fragdraw2/nf,g_sec[3]/(100u*count));
        g_n_fragdraw2=0u;
#ifdef RR_FRAG_SAMPLE
        {
            extern uint32_t g_t_line_s,g_n_line_s;
            rr_printf("RRF2 us/frame sampled=%u line_avg=%u us (frag section=%u)\n",
                      g_n_line_s/nf,
                      g_n_line_s?(g_t_line_s/100u)/(g_n_line_s?g_n_line_s:1u):0u,
                      g_sec[3]/(100u*count));
            g_t_line_s=0u;g_n_line_s=0u;
        }
#endif
#ifdef RR_LINE_SPLIT
        {
            extern uint32_t g_lt1,g_lt2,g_lt3,g_ln;
            uint32_t n=g_ln?g_ln:1u;
            rr_printf("RRF3 us/line conv=%u div=%u bbox=%u (n=%u)\n",
                      (g_lt1/100u)/n,(g_lt2/100u)/n,(g_lt3/100u)/n,g_ln);
            g_lt1=g_lt2=g_lt3=g_ln=0u;
        }
#endif
    }
    gc_uart_report("play","rrootage");
    report("rr_fps=",fps);
    report("rr_fetch_max=",V(0x28));
    rr_printf("RRP us/frame bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u drain=%u menu=%u player=%u bossup=%u foe=%u fragup=%u present=%u engine=%u ringwait=%u\n",
        g_sec[0]/(100u*count),g_sec[1]/(100u*count),g_sec[2]/(100u*count),g_sec[3]/(100u*count),
        g_sec[4]/(100u*count),g_sec[5]/(100u*count),g_sec[6]/(100u*count),g_sec[7]/(100u*count),
        g_sec[8]/(100u*count),g_sec[9]/(100u*count),g_sec[10]/(100u*count),g_sec[11]/(100u*count),
        g_sec[12]/(100u*count),g_sec[13]/(100u*count),g_sec[14]/(100u*count),g_sec[15]/(100u*count));
#ifdef RR_SOA
    /* 各相位期间引擎忙的拍数（B(0x60) 快照差）：定位 11.9ms 引擎时间被谁占。 */
    { extern uint32_t g_eng[16];
      rr_printf("RRG us/frame bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u drain=%u menu=%u player=%u bossup=%u foe=%u fragup=%u present=%u engsum=%u ringwait=%u\n",
        g_eng[0]/(100u*count),g_eng[1]/(100u*count),g_eng[2]/(100u*count),g_eng[3]/(100u*count),
        g_eng[4]/(100u*count),g_eng[5]/(100u*count),g_eng[6]/(100u*count),g_eng[7]/(100u*count),
        g_eng[8]/(100u*count),g_eng[9]/(100u*count),g_eng[10]/(100u*count),g_eng[11]/(100u*count),
        g_eng[12]/(100u*count),g_eng[13]/(100u*count),g_eng[14]/(100u*count),g_eng[15]/(100u*count)); }
    { extern void rr_perf_report1(const char*); rr_perf_report1("frame"); }
#endif
    /* Same split, but only the part of each section spent blocked on the ring. */
#ifdef RR_SOA
    /* 时钟校准：100 ms 内 tick（CLINT 100MHz）、B(0x60)、PER1 busy 各走多少。 */
    {   uint32_t t0=tick(), b0=B(0x60), u0=REG(0xf8100210u);
        while((uint32_t)(tick()-t0) < 10000000u) ;
        rr_printf("CAL tick=%u b60=%u busy=%u\n",
                  (unsigned)(tick()-t0), (unsigned)(B(0x60)-b0), (unsigned)(REG(0xf8100210u)-u0)); }
#endif
#ifdef RR_SOA
    { extern uint32_t g_px_op[16];
      rr_printf("RRDP px solid=%u copy=%u key=%u alpha=%u add=%u mod=%u affine=%u bg3=%u\n",
        g_px_op[1],g_px_op[2],g_px_op[3],g_px_op[4],g_px_op[5],g_px_op[6],g_px_op[7],g_px_op[8]); }
#endif
    rr_printf("RRS us/frame bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u"
              " menu=%u player=%u bossup=%u foe=%u fragup=%u\n",
        g_stall[0]/(100u*count),g_stall[1]/(100u*count),g_stall[2]/(100u*count),
        g_stall[3]/(100u*count),g_stall[4]/(100u*count),g_stall[5]/(100u*count),
        g_stall[6]/(100u*count),g_stall[8]/(100u*count),g_stall[9]/(100u*count),
        g_stall[10]/(100u*count),g_stall[11]/(100u*count),g_stall[12]/(100u*count));
    {   uint32_t sum=0,i;
        for(i=0;i<16;i++)sum+=g_sec_max[i];
        /* unaccounted = wall - (render buckets + update buckets) */
        rr_printf("RRPX us/worst total=%u other=%u bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u"
                  " drain=%u menu=%u player=%u bossup=%u foe=%u fragup=%u present=%u engine=%u ringwait=%u"
                  " cmds=%u frags=%u\n",
            g_frame_max/100u,(g_frame_max>sum?(g_frame_max-sum):0u)/100u,
            g_sec_max[0]/100u,g_sec_max[1]/100u,g_sec_max[2]/100u,g_sec_max[3]/100u,
            g_sec_max[4]/100u,g_sec_max[5]/100u,g_sec_max[6]/100u,g_sec_max[7]/100u,
            g_sec_max[8]/100u,g_sec_max[9]/100u,g_sec_max[10]/100u,g_sec_max[11]/100u,
            g_sec_max[12]/100u,g_sec_max[13]/100u,g_sec_max[14]/100u,g_sec_max[15]/100u,
            g_n_cmd_max,g_n_frag_max);
    }
    memset(g_stall,0,sizeof(g_stall));
    memset(g_sec,0,sizeof(uint32_t)*16);
    memset(g_sec_max,0,sizeof(g_sec_max));g_frame_max=0;
    g_n_cmd_max=0;g_n_frag_max=0;
#ifdef RR_ENGINE_PROF
    /* PER1 event counters, stopped for a coherent snapshot. p00..p13 come from
       blit_dma (busy/sample/cache/read/write), p16..p31 from the SoC shared
       DDR master port. Reading 32 APB registers once per report is noise. */
    {
        static int perf_ok=-1;
        static uint32_t perf_base;
        if(perf_ok<0){
            perf_base=IO_APB_SLAVE_0_INPUT+0x200u;
            perf_ok=REG(perf_base)==0x50455231u;
            if(perf_ok)REG(perf_base+4u)=1u;
        }
        if(perf_ok){
            REG(perf_base+4u)=0u;
            rr_printf("RRP1 ticks=%u",(unsigned)REG(perf_base+8u));
            for(unsigned i=0;i<32;i++)rr_printf(" %x",(unsigned)REG(perf_base+0x10u+i*4u));
            rr_printf("\n");
            REG(perf_base+4u)=1u;
        }
    }
#endif
    telemetry_end();
}
extern uint8_t __rrdata_start[],__rrdata_end[],__rrdata_load[],__rrbss_start[],__rrbss_end[];
void gc_run_rrootage(uint32_t* fb){
    blit_fence();present_wait();
    if(B(0xfc)!=0x52524231u){puts_("rRootage requires updated FPGA (RRB1)\r\n");return;}
    uint32_t saved_cap=burst_cap;
    burst_cap=32;B(0x48)=32;
    memcpy(__rrdata_start,__rrdata_load,(size_t)(__rrdata_end-__rrdata_start));
    memset(__rrbss_start,0,(size_t)(__rrbss_end-__rrbss_start));
    rr_fb=*fb;gc_reset_input();
    gc_uart_report("play","rrootage");
    int code=rr_game_main();
    blit_fence();present_wait();*fb=rr_fb;
    burst_cap=saved_cap;B(0x48)=saved_cap;
    if(code)report("rr_failed=",(uint32_t)code);
    gc_reset_input();gc_uart_report("exit","rrootage");

}

/* 演示模式叠加：屏幕右上角（顶着游戏画面角）两行——
   上行 "FPS nn"，数字按帧率变色（≥55 淡绿 / 40~54 琥珀 / <40 红；普通游玩暗灰）；
   下行 "DEMO"，只在演示模式出现。
   位置：游戏坐标 (640x480) 右对齐到 x≈568，映射到屏幕 80+0.75x ≈ 506，落在
   背景每帧重画的范围 [128,512) 内 → 会被擦掉重画，不留残影、不越界。
   帧率自己算（0.5 s 窗口），不依赖遥测节奏；与 rr_fps 同源口径（1e8 ticks/s）。 */
/* 演示模式叠加：画在**游戏画面之外**的右侧黑边里（游戏坐标 x 512..636 → 屏幕
   464..557，即场地裁剪带 [128,512) 之外、640 映射范围之内），所以不占任何游戏
   元素、也不压 boss 计时器。
   写法：先临时解除场地裁剪（不解除就画不出去），用黑底把上一帧的字擦掉（这块
   本来就是背景黑边），再写两行字，最后恢复裁剪。
   两行都是纯白：上行 "FPS nn"，下行 "DEMO"（仅演示模式）。帧率自己算（0.5 s 窗口），
   与 rr_fps 同口径（1e8 ticks/s）。字形用游戏自己的 letter_draw（d=0 时字形在锚点
   左侧，所以 demo_text 像 num_draw_center 那样从右往左排）。 */
extern int g_cli0, g_cli1;      /* draw2_sim.c 的绘制裁剪边界（游戏坐标） */
/* draw2_sim.c 的绘制原语（本文件不包含那个头，按最小改动就地声明） */
extern void d2_box(float x, float y, float width, float height, int r, int g, int b);
extern void d2_set_clip_x(int x0, int x1);
static void demo_text(const char* s, int x_right, int y, int sz, int r, int g, int b)
{
    int n = 0, i, x = x_right;
    while (s[n]) n++;
    for (i = n - 1; i >= 0; i--) {          /* 最右字符先画，往左走 */
        int c = (unsigned char)s[i];
        if (c != ' ') {
            int idx;
            if (c >= '0' && c <= '9') idx = c - '0';
            else if (c >= 'A' && c <= 'Z') idx = c - 'A' + 10;
            else if (c >= 'a' && c <= 'z') idx = c - 'a' + 10;
            else if (c == '.') idx = 36;
            else if (c == '-') idx = 38;
            else if (c == '+') idx = 39;
            else idx = 37;
            letter_draw(idx, x, y, sz, 0, r, g, b);
        }
        x -= (int)((float)sz * 1.7f);
    }
}
#ifdef RR_SOA
/* 【隔离自检】按 'u' 开关：同参数精灵分别走 CPU 路（d2_shape）与 op9 硬件路
   （sp_draw_bullet），4 行 x 8 列（行=尺寸/路径，列=弹型）。抓帧后逐列比包围盒与主轴角，
   可直接查出某个弹型或某档缩放在两条路之间的几何差异。 */
extern void sp_draw_bullet(float x, float y, float size, int d, int cnt, int type, int colorIdx);
extern void sp_frame_setup(void);
extern void sp_flush(void);
extern void d2_shape(float x, float y, float size, int d, int cnt, int type, int colorIdx);
extern void d2_clear(int r, int g, int b);
uint32_t g_selftest = 0u;
void selftest_draw(void){
    /* g_selftest: 0=关 1=只画 CPU 路(d2_shape) 2=只画 op9 路(sp_draw_bullet)。
       两条路用**完全相同的坐标/尺寸/弹型**：分两次抓帧后逐像素 diff，
       任何差异都只可能来自两条路的绘制行为不同（几何/采样/混合）。
       布局：8 列(弹型 0..7) x 2 行(尺寸 0.6 / 1.4)，都在场地内、不触裁剪边。 */
    static const float sizes[2] = { 0.6f, 1.4f };
    int t, row;
    if (!g_selftest) return;
    d2_clear(0, 0, 0);
    for (row = 0; row < 2; row++) {
        int py = row ? 320 : 120;                     /* 预 3/4 空间 y → 屏 240 / 90 */
        for (t = 0; t < 8; t++) {
            float sx = 100.0f + t * 60.0f;            /* 预空间 x → 屏 155..470 */
            float wx = (sx - 320.0f) / 38.6274f;
            float wy = (240.0f - (float)py) / 38.6274f;
            if (g_selftest == 2) sp_draw_bullet(wx, wy, sizes[row], 0, 0, t, 1);
            else                 d2_shape(wx, wy, sizes[row], 0, 0, t, 1);
        }
    }
    sp_flush();
}
#endif
void demo_overlay(void){
    uint32_t now=tick();
#ifdef RR_SOA
    selftest_draw();          /* 画在场地带内（此时裁剪未解除） */
#endif
    int s0, s1, n=0, k=0;
    char buf[16],t[5];
    uint32_t v;
    if(demo_t0==0u){ demo_t0=now; demo_frames=0u; }
    demo_frames++;
#ifdef RR_MM_DIAG
    {   extern uint32_t g_mm_n,g_mm_dx,g_mm_dy,g_mm_ds,g_mm_dsh,g_mm_dc;
        extern uint32_t g_mm_hx,g_mm_fx,g_mm_hy,g_mm_fy,g_mm_hpx,g_mm_fpx,g_mm_hpy,g_mm_fpy;
        extern uint32_t g_mm_hc,g_mm_fc,g_mm_hs,g_mm_fs,g_mm_hsh,g_mm_fsh,g_mm_hco,g_mm_fco;
        static uint32_t t_last=0u;
        if(now-t_last>=50000000u){
            t_last=now;
            rr_printf("[MM] n=%u | diff x=%u y=%u size=%u shape=%u col=%u cnt=%u\n"
                      "[MM] chg hot  x=%u y=%u px=%u py=%u cnt=%u size=%u shape=%u col=%u\n"
                      "[MM] chg pool x=%u y=%u px=%u py=%u cnt=%u size=%u shape=%u col=%u\n",
                g_mm_n,g_mm_dx,g_mm_dy,g_mm_ds,g_mm_dsh,g_mm_dc,g_mm_dc,
                g_mm_hx,g_mm_hy,g_mm_hpx,g_mm_hpy,g_mm_hc,g_mm_hs,g_mm_hsh,g_mm_hco,
                g_mm_fx,g_mm_fy,g_mm_fpx,g_mm_fpy,g_mm_fc,g_mm_fs,g_mm_fsh,g_mm_fco);
        }
    }
#endif
    if(now-demo_t0>=50000000u){                 /* 0.5 s */
        demo_fps=(uint32_t)((uint64_t)demo_frames*100000000u/(uint64_t)(now-demo_t0));
        demo_frames=0u; demo_t0=now;
    }
    v=demo_fps;
    buf[n++]='F'; buf[n++]='P'; buf[n++]='S'; buf[n++]=' ';
    if(v==0u) buf[n++]='0';
    while(v){ t[k++]=(char)('0'+v%10u); v/=10u; }
    while(k) buf[n++]=t[--k];
    buf[n]=0;
    s0=g_cli0; s1=g_cli1;
    d2_set_clip_x(0, FB_W);                     /* 右边距在场地裁剪带之外 */
    /* 黑底：擦掉上一帧的字（这块在游戏里就是背景黑边，擦完看不出痕迹） */
    d2_box(576.0f, 40.0f, 64.0f, 32.0f, 0, 0, 0);
    demo_text(buf, 636, 20, 11, 255, 255, 255);          /* 上行：帧率（纯白） */
    if(g_demo) demo_text("DEMO", 636, 52, 11, 255, 255, 255);  /* 下行：徽标 */
    d2_set_clip_x(s0, s1);
}
