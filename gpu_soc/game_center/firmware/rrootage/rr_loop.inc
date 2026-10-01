#include "rr_bench.h"
/* Original branch state machine, main's input/present and a bounded clock.
 * The 16 ms game tick and original boss/BulletML/player update order remain. */
#ifdef RR_HOST_TEST
void rr_test_stage(int stage,int md){rr_begin_stage(stage,md);g_status=ST_INGAME;}
#endif
int g_det_sched = 0;   /* 'g' 键切换：1 = 确定性重放调度（每帧恰 1 步） */
/* RRG（2026-09-28）：渲染分相累计（ticks）——begin=frame_begin、rf=render_frame、
 * end=frame_end(含 submit/发布)。telemetry 打均值后清零。 */
uint32_t g_rrg_begin, g_rrg_rf, g_rrg_end;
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
    rr_printf("[rr] ready: 40 stages, 4 modes, 68 barrages\n");
    for(;;){
        uint32_t l0=blit2_hal_tick();
        RrInput in=rr_poll();
        uint32_t l1=blit2_hal_tick();
        if(in.back) { rr_bench_stop(); return 0; }
        if(in.ch=='r') { rr_begin_stage(g_actual_stage,g_actual_mode);g_status=ST_INGAME; }
        if(in.ch=='t') { rr_init_title(); }
        /* n/m/j/o/b drive the descriptor-path diagnostics (see rr_board.h). */
        if(in.ch) rr_diag_key(in.ch);
        if(in.ch=='y'){ rr_bench_start(); g_status=ST_INGAME; }
        if(in.rebase){previous=blit2_hal_tick();remainder=0;}
        g_in_dx=((in.pad&2)!=0)-((in.pad&1)!=0);
        g_in_dy=((in.pad&8)!=0)-((in.pad&4)!=0);
        g_in_btn|=(in.rise&16)!=0;g_in_btn2|=(in.rise&32)!=0;
        if(rr_bench_active()){
            /* 固定场景：自机不动只开火；无敌钉在 invCnt（碰撞仍走 player_foe_hit）。
             * 每帧重钉是因为 player_move 里有 invCnt--。 */
            player_set_input(0,0,1);
            ship.invCnt=0x3fffffff;
        }
        else player_set_input(g_in_dx,g_in_dy,(in.pad&16)!=0);
        uint32_t now=blit2_hal_tick(),delta=now-previous;previous=now;
        /* 逻辑步长恒 16 ms。原 foe.cc 的 >600 弹幕半速慢动作（interval
           16→32 的弹数门控）已按用户要求删除：弹多不再降速，逻辑步率恒
           62.5 步/s 上限。硬件真跟不上时不再靠门控保护管道，而是靠下面的
           每显示帧 1 步钳制整帧平滑掉步——旧版靠累积曾连补 5 步打爆
           foe_pipe/渲染环（fail(8)，hw.c:345 ring-slot 超时），而"每帧恰
           1 步"的节奏已在满池 nf≈1000 下板上验证稳定（det 模式）。
           CLINT is 10 ns/tick so 1 ms = 100000 ticks. */
        uint32_t step_ticks=1600000u;
        if(delta>8000000u)delta=8000000u;
        if (g_det_sched) {
            /* 确定性重放：每显示帧**恰 1 逻辑步**（轨迹由步数决定，与墙钟脱钩）。 */
            delta=step_ticks; remainder=0;
        }
        remainder+=delta;
        unsigned steps=remainder/step_ticks;
        remainder%=step_ticks;
        /* 每显示帧最多 3 个逻辑步：帧超支时世界仍以 min(100%, 48ms/帧时耗) 推进
         * ——20fps 满池 ≈96% 世界速度（钳 1 只有 32%，用户实测"全变慢"）。
         * 3 步连跑的上限防的是旧版 5 步爆管道（fail(8)）；2026-09-26 uncapped
         * 5 步实测可存活，QSC1 后单步更便宜，3 步留一倍余量。 */
        if(steps>3)steps=3;
        for(unsigned step=0;step<steps;step++,logic++){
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

            g_in_btn=g_in_btn2=0;
            SECU(0);
            g_shell_status=g_status;
            g_foe_ship_hit=(g_status==ST_INGAME)?player_foe_hit:0;
            if(g_status==ST_INGAME||g_status==ST_CLEAR){
                player_move(1);player_move_lasers();moveShots();
            }
            SECU(1);
            moveBoss();SECU(2);
            {
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
                uint32_t ft0=blit2_hal_tick();
#else
                uint32_t ft0=0; /* host tick() is ++host_time — do not perturb */
#endif
                int nf=foe_move_all((int)logic);
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
                uint32_t ft1=blit2_hal_tick();
#else
                uint32_t ft1=0;
#endif
                /* nimpl 全池扫 + 逐弹 foe_cmd_live（DDR 随机访问）只服务 bench
                 * 报告——2026-09-28 RRFT 量出它常年在 foe 段里白吃 ~6ms/步，
                 * 加护栏：仅 bench 激活时才扫。正常游玩零开销。 */
                int nimpl=0;
                if(rr_bench_active()){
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
                if(rr_bench_active())rr_bench_step(ft1-ft0,nf,nimpl,step);
            }
            SECU(3);
            frag_move();SECU(4);
            bg_move();
        }
        uint32_t l2=blit2_hal_tick();
        rr_frame_begin();
        uint32_t l2b=blit2_hal_tick();
        g_back_fb=0; /* blit2_fb() names the safe back buffer selected by main. */
        render_frame();
        uint32_t l2r=blit2_hal_tick();
        rr_frame_end();
        uint32_t l3=blit2_hal_tick();
        g_rrg_begin+=l2b-l2; g_rrg_rf+=l2r-l2b; g_rrg_end+=l3-l2r;
        g_loop[0]+=l1-l0;              /* rr_poll (UART + gamepad) */
        g_loop[1]+=l2-l1;              /* input handling + logic steps */
        g_loop[2]+=l3-l2;              /* render + handoff + pacing loop */
        if((frame++%60)==0){
            int bullets=0;
            for(int i=0;i<FOE_MAX;i++)if(foe_live_flag[i]&&foes[i].spc!=BATTERY)bullets++;
            rr_telemetry(frame,logic,g_status,g_actual_stage,g_actual_mode,ship.x,ship.y,boss.shield,laserWidth,bullets);
        }
    }
}
