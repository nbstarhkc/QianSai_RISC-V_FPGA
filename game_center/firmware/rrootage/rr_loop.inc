#include "rr_bench.h"
/* Original branch state machine, main's input/present and a bounded clock.
 * The 16 ms game tick and original boss/BulletML/player update order remain. */
#ifdef RR_HOST_TEST
void rr_test_stage(int stage,int md){rr_begin_stage(stage,md);g_status=ST_INGAME;}
#endif
/* Tilt -> digital steps. The conditioned motion is Q8 and full scale is 256, so
   one step per full-scale frame makes a hard tilt exactly as fast as the stick;
   the sub-step remainder carries into the next frame, so a gentle tilt still
   walks the ship instead of being quantised away. */
extern int bossLastDamage;      /* boss_sim.c */
/* game_center 的震动入口（gc_common.h）。这里只声明，不包含那个头 —— 这个 .inc 也
   被宿主测试编译，拉进整份游戏中心头会连出 APB 寄存器路径。 */
void gc_rumble(uint8_t left,uint8_t right);
#define RR_RT_FIRE 24
static int rr_firing(const RrInput *in) { return in->rt>=RR_RT_FIRE || (in->pad&16)!=0; }
#define RR_MOT_STEP_Q8 256
static int32_t g_mot_acc[2];
static int mot_step(int32_t *acc,int16_t v)
{
    int n=0;
    *acc+=v;
    while(*acc>=RR_MOT_STEP_Q8){*acc-=RR_MOT_STEP_Q8;n++;}
    while(*acc<=-RR_MOT_STEP_Q8){*acc+=RR_MOT_STEP_Q8;n--;}
    if(n>1)n=1; else if(n<-1)n=-1;
    return n;
}
static unsigned rr_stage_step;
static int rr_stage_running;
#ifdef RR_RECIPE_PROFILE
extern uint32_t rr_recipe_active;
void rr_recipe_report(void);
#endif
#ifdef RR_FRAME_TRACE
extern uint32_t rr_trace_first,rr_trace_last,rr_trace_done,rr_trace_present;
typedef struct { uint32_t from,to,nf0,nf,steps,logic,build,drain,present,end; } RrEventTrace;
static RrEventTrace rr_event_trace[384] __attribute__((section(".gcram.rr_event_trace")));
#endif
int rr_game_main(void)
{
    blit2_init();
    if(rr_assets_load()) return 1;
    boss_barrage_table_board();
    d2_bg_cells_bake(250,200,20,100);
    for(int i=0;i<BG_PLANES;i++)
        g_bg_tiles[i]=d2_bg_tile_make(i==0?NULL:g_bg[i].cell,g_bg[i].alpha,250,200,20,5,7,13);
    foe_pools_init();foe_init_tables();foe_init();frag_init();
    mode=RR_MODE;g_aim_use_player=1;player_init(mode);initShots();
    g_foe_ship_hit=player_foe_hit;
    baseSize[0]=Q(0.4);baseSize[1]=Q(0.36);baseSize[2]=Q(0.3);
    title_grid_init();rr_init_title();
    uint32_t previous=blit2_hal_tick(),remainder=0;
    unsigned frame=0,logic=0;
#ifdef RR_FRAME_TRACE
    unsigned trace_n=0,trace_dumped=0;
#endif
    rr_printf("[rr] ready: 40 stages, 4 modes, 68 barrages\n");
    for(;;){
        uint32_t l0=blit2_hal_tick();
#ifdef RR_FRAME_TRACE
        uint32_t scan_ticks=0;
        unsigned trace_from=rr_stage_step,trace_nf0=(unsigned)foe_live_count();
        rr_trace_first=rr_trace_last=rr_trace_done=rr_trace_present=0;
#endif
        RrInput in=rr_poll();
        uint32_t l1=blit2_hal_tick();
        if(in.back) { rr_bench_stop(); return 0; }
        if(in.ch=='r') { rr_begin_stage(g_actual_stage,g_actual_mode);g_status=ST_INGAME; }
        if(in.ch=='t') { rr_init_title(); }
        /* n/m/j/o/b drive the descriptor-path diagnostics (see rr_board.h). */
        if(in.ch) rr_diag_key(in.ch);
        if(in.ch=='y'){ rr_bench_start(); g_status=ST_INGAME; }
#ifdef RR_SOA
        if (g_perf_mode) {   /* PERF element scene: B/X = size, Y = pattern (keys: [ ] v) */
            if (in.rise & 32u) elem_add_size(-50);    /* pad B = GC_B: smaller */
            if (in.rise & 128u) elem_add_size(50);    /* pad X = GC_X: larger */
            if (in.rise & 64u) elem_next_pattern();      /* pad Y = GC_Y */
            if (in.ch == '[') elem_add_size(-50);
            else if (in.ch == ']') elem_add_size(50);
            else if (in.ch == 'v' || in.ch == '|') elem_next_pattern(); /* |: no diagnostic side effect */
            else if (in.ch == '{') elem_add_target(-25);
            else if (in.ch == '}') elem_add_target(25);
            else if (in.ch == '~') {extern void elem_clear(void);elem_clear();}
            else if (in.ch == '^') {extern void elem_toggle_inplace(void);elem_toggle_inplace();}
            else if (in.ch == 'b') elem_bench_restart();   /* 600->2000 in +50 steps */
            else if (in.ch == '=') elem_set_target(1000); /* fixed-size A/B, no ramp */
            else if (in.ch == '+') elem_add_target(100);
            else if (in.ch == '-') elem_add_target(-100);
        }
#endif
        if(in.rebase){previous=blit2_hal_tick();remainder=0;}
        g_in_dx=((in.pad&2)!=0)-((in.pad&1)!=0);
        g_in_dy=((in.pad&8)!=0)-((in.pad&4)!=0);
        /* 体感 = 第二个输入源：不替代摇杆，而是把倾角折成同样的 ±1 步进喂给
           player_set_input，所以自机移动/边界/碰撞一行都没改。每帧钳到 1 步
           （摇杆速度），要更灵敏就在大厅体感设置里加灵敏度。 */
        g_in_dx+=mot_step(&g_mot_acc[0],in.mx);
        g_in_dy+=mot_step(&g_mot_acc[1],in.my);
        if(g_in_dx>1)g_in_dx=1; else if(g_in_dx<-1)g_in_dx=-1;
        if(g_in_dy>1)g_in_dy=1; else if(g_in_dy<-1)g_in_dy=-1;
        g_in_btn|=(in.rise&16)!=0;g_in_btn2|=(in.rise&32)!=0;
        if(rr_bench_active()){
            /* 固定场景：自机不动只开火；无敌钉在 invCnt（碰撞仍走 player_foe_hit）。
             * 每帧重钉是因为 player_move 里有 invCnt--。 */
            player_set_input(0,0,1);
            ship.invCnt=0x3fffffff;
        }
        /* 开火换成 RT 扳机：手指本来就在扳机上，比 A 顺手。扳机有行程，
           轻点（>=24/255）即算按下；GC_A 通路保留，方便没有手柄时用键鼠测。 */
        else player_set_input(g_in_dx,g_in_dy,rr_firing(&in));
        uint32_t now=blit2_hal_tick(),delta=now-previous;previous=now;
        /* 演示模式：关掉上面这条"活弹超阈值就降速"的原版机制（nowait=1 让
           foe_sim 的 interval 恒为 16 ms），这样满屏弹幕也按真速跑 —— 显示的是
           真实性能，而不是游戏自我降速后的好看数字。默认关，不动正常玩法。 */
        nowait = 0;   /* 恢复原版降速：演示模式只保留无敌，不再强行 16ms */
        /* Original foe.cc: interval is 16 ms, raised to 32 when the bullet
           count exceeds processSpeedDownBulletsNum (slow-mo under load).
           Hardcoding 16 ms ignored that and ran up to 5 full foe_move_all
           steps per display frame -- the death-spiral behind 'only a few FPS'.
           CLINT is 10 ns/tick so 1 ms = 100000 ticks. */
        uint32_t step_ticks=(uint32_t)interval*100000u;
        if(step_ticks<160000u)step_ticks=160000u;
        if(step_ticks>3200000u)step_ticks=3200000u;
        if(delta>8000000u)delta=8000000u;
        remainder+=delta;
        unsigned steps=remainder/step_ticks;
        remainder%=step_ticks;
        for(unsigned step=0;step<steps;step++,logic++){
            { extern uint32_t g_logic_no; g_logic_no=(uint32_t)logic; }
        g_sec_t=sec_clock();
        switch (g_status) {
        case ST_TITLE:
            if (g_in_btn) {                       /* 原版 moveTitleMenu 的 PAD_BUTTON1 分支 */
                if (g_slcStg == QUIT_STAGE_NUM) {
                    return 0;                    /* Quit returns to the shared launcher. */
                } else if (g_slcStg < 0) {
                    g_slcMode = MODE_NUM + g_slcStg;   /* 选的是模式格：切模式 */
                    rr_title_demo(g_slcStg);
                } else {
                    rr_begin_stage(g_slcStg, g_slcMode);
                    g_status = ST_INGAME;
                }
            } else {
                /* 原版 moveTitleMenu：方向键在格子上移动（含模式格），换格重起演示 */
                int bs = g_slcStg;
                static int pdx, pdy;
                /* 方向输入（键盘 WASD / 手柄左摇杆、十字键）保留原版格子导航。
                   板载 KEY2/KEY4 已按用户要求移除。 */
                if (g_in_dy > 0 && !pdy) {
                    if (g_slcStg < STAGE_NUM - SAME_RANK_STAGE_NUM) g_slcStg += SAME_RANK_STAGE_NUM;
                    else if (g_slcStg == QUIT_STAGE_NUM) g_slcStg = -MODE_NUM;
                    else g_slcStg = QUIT_STAGE_NUM;
                } else if (g_in_dy < 0 && !pdy) {
                    if (g_slcStg >= 0) g_slcStg -= SAME_RANK_STAGE_NUM;
                    else g_slcStg = QUIT_STAGE_NUM;
                } else if (g_in_dx > 0 && !pdx) {
                    if (g_slcStg >= 0) {
                        if ((g_slcStg % SAME_RANK_STAGE_NUM) < SAME_RANK_STAGE_NUM - 1 &&
                            g_slcStg != QUIT_STAGE_NUM) g_slcStg++;
                    } else if (g_slcStg < -1) g_slcStg++;
                } else if (g_in_dx < 0 && !pdx) {
                    if (g_slcStg >= 0) {
                        if ((g_slcStg % SAME_RANK_STAGE_NUM) > 0 && g_slcStg != QUIT_STAGE_NUM) g_slcStg--;
                    } else if (g_slcStg > -MODE_NUM) g_slcStg--;
                }
                pdx = g_in_dx; pdy = g_in_dy;
                if (g_slcStg != bs) { rr_title_demo(g_slcStg); g_titleCnt = 0; }
                if (g_in_btn2) {          /* 原版 PAD_BUTTON2：循环切模式 */
                    g_slcMode = (g_slcMode + 1) % MODE_NUM;
                    rr_title_demo(g_slcStg);
                    g_titleCnt = 0;
                }
            }
            g_titleCnt++;
            break;
        case ST_INGAME:
            if (gameOver) { g_status = ST_GAMEOVER; g_goCnt = 0; }
            else if (boss.state >= DESTROIED_END) { g_status = ST_CLEAR; g_clearCnt = 0; }
            break;
        case ST_GAMEOVER:
            if (g_goCnt > 900 || (g_goCnt > 128 && g_in_btn)) {
                rr_init_title();
                g_status = ST_TITLE;
            }
            g_goCnt++;
            break;
        case ST_CLEAR:
            if (g_clearCnt > 150 || (g_clearCnt > 60 && g_in_btn)) {
                rr_init_title();
                g_status = ST_TITLE;
            }
            g_clearCnt++;
            break;
        }

            if(g_status==ST_INGAME){
                if(!rr_stage_running){rr_stage_step=0;rr_stage_running=1;}
                rr_stage_step++;
            }else rr_stage_running=0;
            g_in_btn=g_in_btn2=0;
            bossLastDamage=0;   /* 本步是否打到 BOSS，步进结束再读 */
            SECU(0);
            g_shell_status=g_status;
            g_foe_ship_hit=(g_status==ST_INGAME)?player_foe_hit:0;
            /* 演示模式：自机无敌（和风暴 bench 同手法，每步重钉是因为 player_move
               里会 invCnt--）。碰撞判定照旧走 player_foe_hit，只是不掉命。 */
            if(g_demo)ship.invCnt=1000;
#ifdef RR_SOA
            if (g_perf_mode) ship.invCnt = 700;   /* 测试模式：只在这个模式里无敌 */
#endif
            if(g_status==ST_INGAME||g_status==ST_CLEAR){
                player_move(1);player_move_lasers();moveShots();
            }
            SECU(1);
#ifdef RR_PERF_UPDATE_PROF
            uint32_t pu0=blit2_hal_tick();
#endif
            moveBoss();
#ifdef RR_PERF_UPDATE_PROF
            uint32_t pu1=blit2_hal_tick();
#endif
#ifdef RR_SOA
            if (g_perf_mode) elem_step((int)boss.x, (int)boss.y);
#endif
#ifdef RR_PERF_UPDATE_PROF
            if(g_perf_mode){
                static uint32_t pb,pe,pn;
                pb+=pu1-pu0;pe+=blit2_hal_tick()-pu1;
                if(++pn==600){rr_printf("RRUPDATE boss=%u elem=%u n=600 ticks_per_step\n",pb/pn,pe/pn);pb=pe=pn=0;}
            }
#endif
            SECU(2);
            {
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
                uint32_t ft0=blit2_hal_tick();
#else
                uint32_t ft0=0; /* host tick() is ++host_time — do not perturb */
#endif
#ifdef RR_RECIPE_PROFILE
                rr_recipe_active=(g_status==ST_INGAME && rr_stage_step>=250 && rr_stage_step<=500);
#endif
                int nf=foe_move_all((int)logic);

#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
                uint32_t ft1=blit2_hal_tick();
#else
                uint32_t ft1=0;
#endif
                int nimpl=0;
#ifdef RR_FRAME_TRACE
                uint32_t scan_start=blit2_hal_tick();
#endif
#ifndef RR_SCAN_BASELINE
                if(rr_bench_active())
#endif
                {
                for(int bi=0;bi<FOE_MAX;bi++){
                    /* 只数“还在跑命令”的 impl：ACTIVE_BULLET 在 BML end 后不会改 spc，
                     * 数 spc 会把僵尸 VM 算进去（实测 334/步 vs 真活跃 ~5）。 */
                    if(!foe_live_flag[bi]||foes[bi].spc!=ACTIVE_BULLET)continue;
                    /* g_cmd_used 是 foe_sim 私有；用 bml 侧无法直接探，退回
                     * “活着的 ACTIVE 且 cntTotal 还在涨”意义不大。这里改数
                     * foe_cmd_live()（见 foe_sim），见下。 */
                    nimpl+=foe_cmd_live(bi);
                }
                }
#ifdef RR_FRAME_TRACE
                scan_ticks+=blit2_hal_tick()-scan_start;
#endif
                if(rr_bench_active())rr_bench_step(ft1-ft0,nf,nimpl);
            }
            SECU(3);
            frag_move();SECU(4);
            /* 打到 BOSS 就震：强度跟本步扣的血走，每次命中都重新计时，所以连射
               是持续嗡、停火约 120ms 后自动停。 */
            /* 打到 BOSS 就低强度持续震（用户要的就是"轻、但一直有"）：基础 40，
               随这一帧扣血微增，封顶 48。停火后由 gc_rumble_poll 的释放段真正停住。 */
            if(bossLastDamage>0){
                int d=bossLastDamage; if(d>64)d=64;
                gc_rumble((uint8_t)(40+d/8),(uint8_t)(40+d/8));
            }
            bg_move();
        }
        uint32_t l2=blit2_hal_tick();
        rr_frame_begin();
        g_back_fb=0; /* blit2_fb() names the safe back buffer selected by main. */
        render_frame();demo_overlay();rr_frame_end();
        uint32_t l3=blit2_hal_tick();
#ifdef RR_FRAME_TRACE
        if(g_status==ST_INGAME && rr_stage_step>=250 && rr_stage_step<=500 && trace_n<384){
            RrEventTrace *e=&rr_event_trace[trace_n++];
            e->from=trace_from;e->to=rr_stage_step;e->nf0=trace_nf0;e->nf=(unsigned)foe_live_count();e->steps=steps;
            e->logic=l2-l1;e->build=rr_trace_last-l2;e->drain=rr_trace_done-rr_trace_last;
            e->present=rr_trace_present-rr_trace_done;e->end=l3-l0;
        }
        if(g_status==ST_INGAME && rr_stage_step>500 && trace_n && !trace_dumped){
            uint32_t ca=blit2_hal_tick(),cb=blit2_hal_tick();
            rr_printf("RREVENT count=%u pair=%u seed=%d\n",trace_n,cb-ca,stageSeed);
            for(unsigned ti=0;ti<trace_n;ti++){
                const RrEventTrace *e=&rr_event_trace[ti];
                rr_printf("RRE from=%u to=%u nf0=%u nf=%u steps=%u logic=%u build=%u drain=%u present=%u end=%u\n",
                    e->from,e->to,e->nf0,e->nf,e->steps,e->logic,e->build,e->drain,e->present,e->end);
            }
            rr_printf("RREVENT done\n");trace_dumped=1;
#ifdef RR_RECIPE_PROFILE
            rr_recipe_report();
#endif
        }
#endif
        g_loop[0]+=l1-l0;              /* rr_poll (UART + gamepad) */
        g_loop[1]+=l2-l1;              /* input handling + logic steps */
        g_loop[2]+=l3-l2;              /* render + handoff + pacing loop */
        if((frame++%60)==0){
            int bullets=0;
            for(int i=0;i<FOE_MAX;i++)if(foe_live_flag[i]&&foes[i].spc!=BATTERY)bullets++;
            rr_printf("RRALIGN step=%u seed=%d\n",rr_stage_step,stageSeed);
            rr_telemetry(frame,logic,g_status,g_actual_stage,g_actual_mode,ship.x,ship.y,boss.shield,laserWidth,bullets);
        }
    }
}
