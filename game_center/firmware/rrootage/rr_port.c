/* Main-engine adapter; no branch MMIO, frame scheduler or CPU pixel renderer. */
#include "game.h"
#include "gc_common.h"
#include "rr_board.h"
#include "atlas_table.h"
#include "barrage_table.h"
#include <string.h>

Blit2 blit2;
uint32_t blit2_ext_features=1;
static uint32_t rr_fb,rr_start,rr_cells;
static unsigned arena_used;
static uint8_t arena[10u*1024u*1024u] __attribute__((aligned(16)));
static uint8_t barrage[RR_BARRAGE_BLOB_SIZE] __attribute__((aligned(8)));
static uint32_t bg_params[24];
extern uint32_t g_sec[16];
extern int d2_cmd_count(void);          /* draw2_sim.c: descriptors emitted this frame */
extern long d2_bbox_pixels(void);       /* draw2_sim.c: summed command bounding boxes */
/* Cost ladder for the descriptor path (see rr_board.h). */
int rr_diag_stage;
static uint32_t ladder_desc[16][20]
    __attribute__((section(".ddr_bss"),aligned(64)));
/* Paired A/B: alternate the diagnostic mode every rendered frame and keep two
   independent section accumulators, so slow game phases cannot bias one arm. */
int rr_diag_ab=-1;
static const uint8_t ab_pairs[][2]={{0,1},{0,2},{0,3},{0,5}};
static const char* const ab_names[]={"real/map","real/stores","real/probe","real/nosplit"};
static uint32_t ab_sum[2][16],ab_n[2],ab_parity;
static uint32_t ab_prev[16];
static void rr_diag_apply(int mode){
    rr_diag_mode=mode;
    rr_diag_stage=(mode==1)?1:(mode==2)?2:0;
    rr_diag_prof=(mode==3);
    rr_diag_nosplit=(mode==5);
}
/* 'c' memory-latency probe: same 64-byte working set in the three states the
   rRootage path touches (high-DDR CPU scratch, application DDR, on-chip RAM). */
/* 'v' submission microbenchmark: one fixed 16x16 affine descriptor, timed over
   N commands with only two timer reads. Ladder: 1 = map math only, 2 = plus the
   20 descriptor stores into the scratch ring, 0 = the real ring (adds the APB
   doorbell, cache publishes and engine back-pressure). */
static void rr_pushbench(void){
    uint32_t desc[20]={
        BL2_AFFINE,RR_ATLAS_BASE,rr_fb,16,16,64,FB_STRIDE,0,0,255,
        0x10000,0,0,0x10000,0,0,16,16,AF_ADD,8};
    for(int stage=1;stage<=2;stage++){
        rr_diag_stage=stage;
        uint32_t t0=tick();
        for(int i=0;i<2000;i++)blit2_desc_write(i,desc);
        uint32_t t1=tick();
        rr_printf("[rr] pushbench stage=%d %u ticks/op\n",stage,(t1-t0)/2000u);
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
void rr_diag_key(char c){
    switch(c){
    case 'c': rr_membench(); break;
    case 'v': rr_pushbench(); break;
    case 'n': rr_diag_nopush^=1; rr_printf("[rr] nopush=%d\n",rr_diag_nopush); break;
    case 'm': rr_diag_prof^=1;   rr_printf("[rr] submitprobe=%d\n",rr_diag_prof); break;
    case 'j': rr_diag_stage=(rr_diag_stage+1)%3; rr_printf("[rr] stage=%d\n",rr_diag_stage); break;
    case 'o': rr_diag_nosplit^=1; rr_printf("[rr] nosplit=%d\n",rr_diag_nosplit); break;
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
void blit2_desc_write(int idx,const uint32_t d[20]){
    (void)idx;
    if(d[0]==BL2_BG3){if(!rr_diag_stage)grid_submit(d);return;}
    Affine a={0};int x,y;if(!map_rect(d,&a,&x,&y))return;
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
void rr_frame_begin(void){
    if(rr_diag_ab>=0){
        rr_diag_apply(ab_pairs[rr_diag_ab][ab_parity&1u]);
        for(int i=0;i<16;i++)ab_prev[i]=g_sec[i];
    }
    rr_engine_start=eng_cycles;rr_ring_start=stage_eng[0];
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
    blit_batch_end();g_sec[7]+=tick()-t;t=tick();
    rr_fb=present(rr_fb);g_sec[13]+=tick()-t;
    g_sec[14]+=eng_cycles-rr_engine_start;g_sec[15]+=stage_eng[0]-rr_ring_start;
    if(rr_diag_ab>=0){
        unsigned par=ab_parity&1u;
        for(int i=0;i<16;i++)ab_sum[par][i]+=g_sec[i]-ab_prev[i];
        ab_n[par]++;ab_parity++;
    }
    while((uint32_t)(tick()-rr_start)<FRAME_CYCLES)uart_service();
}
RrInput rr_poll(void){
    rr_start=tick();
    GcInput in=gc_poll();RrInput r={in.pad,in.rise,in.back,0,in.ch};
    if(in.hold){gc_hold_for_capture(rr_fb);r.rebase=1;}
    if(in.grab){present_wait();gc_capture(V(0x10));r.rebase=1;}
    return r;
}
void rr_telemetry(unsigned frame,unsigned logic,int status,int stage,int mode,
                  int x,int y,int shield,int laser,int bullets){
    static uint32_t previous_time,previous_frame;
    static uint32_t prev_ec,prev_sq,prev_line,prev_box,prev_qd,prev_flush,prev_stall,prev_nopush;
    static uint32_t prev_submit,prev_flusht;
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
    gc_uart_report("play","rrootage");
    report("rr_fps=",fps);
    report("rr_fetch_max=",V(0x28));
    rr_printf("RRP us/frame bg=%u boss=%u laser=%u frag=%u ship=%u bullet=%u hud=%u drain=%u menu=%u player=%u bossup=%u foe=%u fragup=%u present=%u engine=%u ringwait=%u\n",
        g_sec[0]/(100u*count),g_sec[1]/(100u*count),g_sec[2]/(100u*count),g_sec[3]/(100u*count),
        g_sec[4]/(100u*count),g_sec[5]/(100u*count),g_sec[6]/(100u*count),g_sec[7]/(100u*count),
        g_sec[8]/(100u*count),g_sec[9]/(100u*count),g_sec[10]/(100u*count),g_sec[11]/(100u*count),
        g_sec[12]/(100u*count),g_sec[13]/(100u*count),g_sec[14]/(100u*count),g_sec[15]/(100u*count));
    memset(g_sec,0,sizeof(uint32_t)*16);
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
