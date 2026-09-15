# -*- coding: utf-8 -*-
"""第十二轮：时序/输入三处修正（对着原版 rr.c 的语义）

1) 原版主循环是 **wall-clock 追帧**：frame = (now-prv)/16ms，跑到 1..5 步逻辑/渲染帧，
   超过 5 步就截到 5 并把基准拉回现在（rr.c 主循环逐字）。我们原来 1 步/帧，
   于是 13.6 fps 时整个游戏时间只有 60 Hz 的 23% —— 用户感觉"整个游戏时间变慢了"。
2) 板载方向键有 key-up（低有效）→ 电平触发：松手立刻停。原来把"串口专用"的
   10 步自动松开也套在板载键上，松手后还会飘 ~10 步（13.6 fps 下 ~0.74 s）。
3) g_in_btn / g_in_btn2 原来只置位不清零 → 粘住：标题确认一次以后每帧都再确认
   （回到标题会立刻自动开局）。改成每个逻辑步消费掉（原版 moveTitleMenu 的 mnp=0 同义）。

另外日志加 nf（本帧逻辑步数）/ tps（32 帧平均逻辑步率）/ bbox 像素，方便上板看时序。
"""
import io

BS = chr(92)
CRL = chr(13) + chr(10)


def load(p):
    s = io.open(p, encoding='utf-8', newline='').read()
    return s, (CRL if CRL in s else '\n')


def save(p, s):
    io.open(p, 'w', encoding='utf-8', newline='').write(s)


def rep(s, old, new, label, cr):
    o, n = old.replace('\n', cr), new.replace('\n', cr)
    if o in s:
        print('  ok:', label)
        return s.replace(o, n, 1)
    print('  MISS:', label)
    return s


p = 'sim/frame_sim.c'
s, CR = load(p)

# ---------- P1: 输入块（板载键电平触发 + 方向合成 + 清刀） ----------
old_in = """        /* UART 按键：WASD/hjkl 移动，空格切换射击，回车/空格 在标题里开始游戏 */
        {
            static int kdx, kdy, kshoot = 1, kbtn = 0, kprev = 0, kbtn2 = 0, kprev2 = 0;
            static int kdir_tick = -1000;   /* 最后一次方向键的帧号（串口没有"松键"事件） */
            int ch, n;
            for (n = 0; n < 16; n++) {
                ch = rr_uart_getc();
                if (ch < 0) break;
                if (ch == 0x1b) { kdx = kdy = 0; continue; }
                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') { kdx = -1; kdir_tick = tick; }
                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') { kdx = 1; kdir_tick = tick; }
                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') { kdy = -1; kdir_tick = tick; }
                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') { kdy = 1; kdir_tick = tick; }
                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;
                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;
                else if (ch == 'm' || ch == 'M') kbtn2 = 1;
                else if (ch == '.') { kdx = kdy = 0; }
                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */
            }
            /* 自动松键：最后一次方向键后 HOLD 帧内没有新按键就停（串口收不到 key-up） */
            if ((kdx || kdy) && (tick - kdir_tick) > 10) { kdx = kdy = 0; }
            /* ---- 板载 4 键并入输入。游戏内：KEY1=上 KEY2=左 KEY3=下 KEY4=右；
             * 标题里改成单键确定（访谈确认）：KEY3(下)=开始、KEY2/KEY4=选关∓1、KEY1=切模式 ---- */
            {
                static uint32_t kr_prev = 0, kr_last = 0;
                uint32_t kr = rr_keys();
                uint32_t kr_edge = kr & ~kr_prev;      /* 新按下的位 */
                kr_prev = kr;
                if (g_status == ST_TITLE) {
                    if (kr_edge & 4u) g_in_btn = 1;               /* KEY3 下 = 开始 */
                    if (kr_edge & 1u) g_in_btn2 = 1;              /* KEY1 上 = 切模式 */
                    if (kr_edge & 2u) { g_menu_dx = -1; }         /* KEY2 左 = 关卡 -1 */
                    if (kr_edge & 8u) { g_menu_dx = 1; }          /* KEY4 右 = 关卡 +1 */
                } else {
                    if (kr & 1u) kdy = -1;          /* KEY1 上 */
                    if (kr & 2u) kdx = -1;          /* KEY2 左 */
                    if (kr & 4u) kdy = 1;           /* KEY3 下 */
                    if (kr & 8u) kdx = 1;           /* KEY4 右 */
                    if (kr) kdir_tick = tick;       /* 按住=持续移动 */
                }
                if (kr != kr_last) {            /* 按键变化打一行，方便核对接线 */
                    kr_last = kr;
                    rr_printf("[rr] keys %x\\n", (unsigned)kr);
                }
            }
            player_set_input(kdx, kdy, kshoot);
            g_in_dx = kdx; g_in_dy = kdy;
            if (kbtn && !kprev) g_in_btn = 1; kprev = kbtn; kbtn = 0;
            if (kbtn2 && !kprev2) g_in_btn2 = 1; kprev2 = kbtn2; kbtn2 = 0;
        }"""
new_in = """        /* ---- 输入（每渲染帧采一次，跟原版 rr.c 一样：一帧内的 N 个逻辑步看到同一份输入）----
         * 串口键收不到 key-up → 最后一次方向键后 10 个逻辑步自动松开（约 160 ms）；
         * 板载键有 key-up（低有效）→ **电平触发**，松手立刻停。板载键优先。 */
        int kdx, kdy;
        {
            static int udx, udy, kshoot = 1, kbtn = 0, kprev = 0, kbtn2 = 0, kprev2 = 0;
            static int kdir_tick = -1000;   /* 最后一次串口方向键的逻辑步号 */
            static uint32_t kr_last = 0;
            int ch, n, bdx = 0, bdy = 0;
            for (n = 0; n < 16; n++) {
                ch = rr_uart_getc();
                if (ch < 0) break;
                if (ch == 0x1b) { udx = udy = 0; continue; }
                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') { udx = -1; kdir_tick = tick; }
                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') { udx = 1; kdir_tick = tick; }
                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') { udy = -1; kdir_tick = tick; }
                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') { udy = 1; kdir_tick = tick; }
                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;
                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;
                else if (ch == 'm' || ch == 'M') kbtn2 = 1;
                else if (ch == '.') { udx = udy = 0; }
                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */
            }
            if ((udx || udy) && (tick - kdir_tick) > 10) { udx = udy = 0; }
            /* ---- 板载 4 键。游戏内：KEY1=上 KEY2=左 KEY3=下 KEY4=右（电平，松手即停）；
             * 标题里单键菜单（边缘检测）：KEY3(下)=开始、KEY2/KEY4=选关∓1、KEY1=切模式 ---- */
            {
                uint32_t kr = rr_keys();
                uint32_t kr_edge = kr & ~kr_last;      /* 新按下的位 */
                kr_last = kr;
                if (g_status == ST_TITLE) {
                    if (kr_edge & 4u) g_in_btn = 1;               /* KEY3 下 = 开始 */
                    if (kr_edge & 1u) g_in_btn2 = 1;              /* KEY1 上 = 切模式 */
                    if (kr_edge & 2u) { g_menu_dx = -1; }         /* KEY2 左 = 关卡 -1 */
                    if (kr_edge & 8u) { g_menu_dx = 1; }          /* KEY4 右 = 关卡 +1 */
                } else {
                    if (kr & 1u) bdy = -1;          /* KEY1 上 */
                    if (kr & 2u) bdx = -1;          /* KEY2 左 */
                    if (kr & 4u) bdy = 1;           /* KEY3 下 */
                    if (kr & 8u) bdx = 1;           /* KEY4 右 */
                }
                if (kr_edge) rr_printf("[rr] keys %x\\n", (unsigned)kr);   /* 按键沿打一行，核对接线 */
            }
            kdx = bdx ? bdx : udx;              /* 板载优先，其次串口 */
            kdy = bdy ? bdy : udy;
            player_set_input(kdx, kdy, kshoot);
            g_in_dx = kdx; g_in_dy = kdy;
            if (kbtn && !kprev) g_in_btn = 1; kprev = kbtn; kbtn = 0;
            if (kbtn2 && !kprev2) g_in_btn2 = 1; kprev2 = kbtn2; kbtn2 = 0;
        }"""
s = rep(s, old_in, new_in, 'P1 输入块', CR)

# ---------- P2: 主循环改成 wall-clock 追帧 ----------
old_loop = """    uint32_t ring_done[2] = { 0u, 0u };   /* 每个环上一批画完后的 desc_done 目标 */
    for (tick = 0;; tick++) {
        /* 计时分段：upd 游戏更新 / build 命令生成 / sub 等引擎空闲+敲门铃 / pres present+vsync */
        uint32_t t0 = blit2_hal_tick(), ta, t1, t2, t3;"""
new_loop = """    uint32_t ring_done[2] = { 0u, 0u };   /* 每个环上一批画完后的 desc_done 目标 */
    uint32_t prv_us = blit2_hal_tick() / 100u;   /* 原版 rr.c 的 prvTickCount（µs） */
    uint32_t tps_tick0 = 0u, tps_us0 = prv_us;   /* 逻辑步率统计窗口 */
    int frame, nstep;
    for (frame = 0;; frame++) {
        /* 计时分段：upd 游戏更新 / build 命令生成 / sub 等引擎空闲+敲门铃 / pres present+vsync */
        uint32_t t0 = blit2_hal_tick(), ta, t1, t2, t3;
        int istep;"""
s = rep(s, old_loop, new_loop, 'P2a 循环头', CR)

old_steps = """        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */
        switch (g_status) {"""
new_steps = """        /* ---- 原版 rr.c 主循环的时序：按**真实流逝时间**决定这一帧跑几个逻辑步 ----
         * frame = (now-prv)/16ms，至少 1 步；>5 步（迟到 >80 ms）截到 5 并重置基准。
         * 原文：if (frame<=0){frame=1; SDL_Delay(到下一拍); prv+=interval;}
         *       else if (frame>5){frame=5; prvTickCount=nowTick;}
         *       else prvTickCount += frame*interval;
         * 我们不会"早于 16 ms"（一帧 70+ ms），所以 frame<=0 分支只做基准回拉（没有可 Delay 的对象）。*/
        {
            uint32_t now_us = blit2_hal_tick() / 100u;
            uint32_t dt_us = now_us - prv_us;
            int n = (int)(dt_us / 16000u);
            if (n <= 0) { n = 1; prv_us = now_us; }
            else if (n > 5) { n = 5; prv_us = now_us; }
            else prv_us += (uint32_t)n * 16000u;
            nstep = n;
        }
        for (istep = 0; istep < nstep; istep++, tick++) {
        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */
        switch (g_status) {"""
s = rep(s, old_steps, new_steps, 'P2b 追帧头', CR)

# 状态机结束后：g_in_btn 消费清零 + 逻辑步收尾
old_tail = """            g_clearCnt++;
            break;
        }
        if (tick >= 2) blit2_ring_wait(ring_done[tick & 1]);   /* 该环上一批必须先画完 */
        blit2_ring_select(tick & 1);"""
new_tail = """            g_clearCnt++;
            break;
        }
        /* 按键沿只给一个逻辑步用（原版 moveTitleMenu 的 mnp=0 同义）：
         * 否则确认一次后会每步都再确认，回到标题就立刻自动开局 */
        g_in_btn = 0; g_in_btn2 = 0;
        g_menu_dx = 0;
        /* 原版 move() 里每步都要跑的游戏更新 */
        if (g_status == ST_INGAME || g_status == ST_CLEAR) {
            player_move(1);
            player_move_lasers();
            moveShots();
        }
        moveBoss();
        foe_move_all(tick);
        frag_move();
        bg_move();
        g_shell_status = g_status;
        g_foe_ship_hit = (g_status == ST_INGAME) ? player_foe_hit : 0;   /* 演示/结算不判定碰撞 */
        }   /* 逻辑步循环结束（N 步 = 原版 frame 步） */
        if (frame >= 2) blit2_ring_wait(ring_done[frame & 1]);   /* 该环上一批必须先画完 */
        blit2_ring_select(frame & 1);"""
s = rep(s, old_tail, new_tail, 'P2c 步循环收尾', CR)

# 删掉原来"帧末"的那份 move()（现在在步循环里）
old_move = """        /* 原版 move()：TITLE 只跑 boss/foes/background；GAMEOVER 再加 frags；其余全跑 */
        if (g_status == ST_INGAME || g_status == ST_CLEAR) {
            player_move(1);
            player_move_lasers();
            moveShots();
        }
        moveBoss();
        foe_move_all(tick);
        frag_move();
        bg_move();
        g_shell_status = g_status;
        g_foe_ship_hit = (g_status == ST_INGAME) ? player_foe_hit : 0;   /* 演示/结算不判定碰撞 */
        ta = blit2_hal_tick();"""
new_move = """        ta = blit2_hal_tick();"""
s = rep(s, old_move, new_move, 'P2d 删掉旧的每帧 move', CR)

# 环/日志索引 tick -> frame
s = rep(s, "        ring_done[tick & 1] = blit2_ring_expect();",
        "        ring_done[frame & 1] = blit2_ring_expect();", 'P2e ring_done 索引', CR)
s = rep(s, """        if (blit2.last_error) {
            if ((tick & 31) == 0)""",
        """        if (blit2.last_error) {
            if ((frame & 31) == 0)""", 'P2f error 日志索引', CR)
s = rep(s, """        if (tick > 0 && !blit2_sc_pending()) {""",
        """        if (frame > 0 && !blit2_sc_pending()) {""", 'P2g present 索引', CR)

# 日志：加 nf / tps / bbox
old_log = """        {   /* 每 32 帧一行；**慢帧（>100 ms）逐帧上报**，否则重载阶段几十秒才出一行，看着像死机 */
            uint32_t frame_us = (t3 - t0) / 100u;
        if ((tick & 31) == 0 || frame_us > 100000u) {
            rr_printf("[rr] tick %d st %d lives %d ship(%d,%d) cmds %d cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u\\n",
                      tick, g_status, lives,
                      (int)((float)ship.x / FIELD_SCREEN_RATIO * D2_PX),
                      (int)(-(float)ship.y / FIELD_SCREEN_RATIO * D2_PX),
                      d2_cmd_count(), (unsigned)blit2.est_cycles,
                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u),
                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u),
                      (unsigned)blit2_slow_ms,"""
new_log = """        {   /* 每 32 帧一行；**慢帧（>100 ms）逐帧上报**，否则重载阶段几十秒才出一行，看着像死机 */
            uint32_t frame_us = (t3 - t0) / 100u;
            uint32_t rate = (uint32_t)blit2_hal_tick() / 100u - tps_us0;
            unsigned tps = rate ? (unsigned)(((uint32_t)(tick - tps_tick0) * 1000000u) / rate) : 0u;
            tps_tick0 = (uint32_t)tick; tps_us0 = (uint32_t)blit2_hal_tick() / 100u;
        if ((frame & 31) == 0 || frame_us > 100000u) {
            rr_printf("[rr] tick %d nf %d tps %u st %d lives %d ship(%d,%d) cmds %d bbox %u cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u\\n",
                      tick, nstep, tps, g_status, lives,
                      (int)((float)ship.x / FIELD_SCREEN_RATIO * D2_PX),
                      (int)(-(float)ship.y / FIELD_SCREEN_RATIO * D2_PX),
                      d2_cmd_count(), (unsigned)d2_stats.px_bbox, (unsigned)blit2.est_cycles,
                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u),
                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u),
                      (unsigned)blit2_slow_ms,"""
s = rep(s, old_log, new_log, 'P2h 日志加 nf/tps/bbox', CR)

# 分节统计窗口注释：/3200 是按 32 帧算的，逻辑步 >>> 帧数，这里不变（仍是 32 帧均值）
save(p, s)
print('frame_sim.c 时序/输入补丁完成')
