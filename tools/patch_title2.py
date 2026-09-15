# -*- coding: utf-8 -*-
"""把标题/游戏结束状态机接到更新与绘制上（板端）。PC 端保持"永远 IN_GAME"的旧口径。"""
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
        return s.replace(o, n)
    print('  MISS:', label)
    return s


p = 'sim/frame_sim.c'
s, CR = load(p)

# 1) 板端：状态全局（含输入边沿），供 render_frame 分支
s = rep(s,
        "#ifdef RR_BOARD\n/* render_frame 分节计时（板端）：定位\"命令生成\"到底花在哪一段 */",
        "#ifdef RR_BOARD\n" + CR +
        "int g_in_dx, g_in_dy, g_in_btn;     /* UART 输入状态（板端主循环每帧更新） */" + CR +
        "static int g_shell_status = 1;      /* 0=TITLE 1=IN_GAME 2=GAMEOVER 3=STAGE_CLEAR */" + CR +
        "/* render_frame 分节计时（板端）：定位\"命令生成\"到底花在哪一段 */",
        'shell globals', CR)

# 2) render_frame：按状态裁剪绘制 + 叠加标题/结算
s = rep(s,
        "    /* drawLasers */" + CR +
        "    for (i = 0; i < LASER_MAX; i++) {",
        "    /* drawLasers（原版 TITLE/GAMEOVER 不画自机相关的东西） */" + CR +
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status == 1 || g_shell_status == 3)" + CR +
        "#endif" + CR +
        "    for (i = 0; i < LASER_MAX; i++) {",
        'lasers gated', CR)
s = rep(s,
        "    SEC(2);" + CR +
        "    /* drawShots（IKA/GW 的自机弹） */" + CR +
        "    drawShots();",
        "    SEC(2);" + CR +
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status == 1 || g_shell_status == 3)" + CR +
        "#endif" + CR +
        "    drawShots();                                    /* drawShots（IKA/GW 的自机弹） */",
        'shots gated', CR)
s = rep(s,
        "    /* drawFrags */" + CR +
        "    {" + CR +
        "        const Frag* fp = frag_pool();",
        "    /* drawFrags（TITLE 不画碎片） */" + CR +
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status != 0)" + CR +
        "#endif" + CR +
        "    {" + CR +
        "        const Frag* fp = frag_pool();",
        'frags gated', CR)
s = rep(s,
        "    /* drawShip */" + CR +
        "    {" + CR +
        "        int ic = ship.invCnt & 31;",
        "    /* drawShip */" + CR +
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status == 1 || g_shell_status == 3)" + CR +
        "#endif" + CR +
        "    {" + CR +
        "        int ic = ship.invCnt & 31;",
        'ship gated', CR)
s = rep(s,
        "    /* drawBossState：计时器点阵字 + 血条 + 血条上的数字（boss.cc:980） */" + CR +
        "    if (boss.state >= ATTACKING) {",
        "    /* drawBossState（原版只在 IN_GAME / STAGE_CLEAR 画） */" + CR +
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status == 1 || g_shell_status == 3)" + CR +
        "#endif" + CR +
        "    if (boss.state >= ATTACKING) {",
        'hud gated', CR)
# 结算叠加
s = rep(s,
        "    SEC(6);   /* 6 = HUD/文字 */",
        "#ifdef RR_BOARD" + CR +
        "    if (g_shell_status == 0) title_draw();          /* TITLE：logo + 关卡格子 */" + CR +
        "    else if (g_shell_status == 2) gameover_draw();  /* GAME OVER 文字 */" + CR +
        "#endif" + CR +
        "    SEC(6);   /* 6 = HUD/文字 */",
        'overlays', CR)

# 3) 标题的初始化：把原来的 stage3 直接开局换成先起标题演示
s = rep(s,
        "    mode = RR_MODE;" + CR +
        "    g_aim_use_player = 1;      /* 原版 foe.cc 的 getPlayerDeg：对着自机打 */" + CR +
        "    player_init(mode);" + CR +
        "    initShots();" + CR +
        "    g_foe_ship_hit = shots_foe_hit;",
        "    mode = RR_MODE;" + CR +
        "    g_aim_use_player = 1;      /* 原版 foe.cc 的 getPlayerDeg：对着自机打 */" + CR +
        "    player_init(mode);" + CR +
        "    initShots();" + CR +
        "    g_foe_ship_hit = player_foe_hit;",
        'hook = player_foe_hit', CR)

s = rep(s,
        "    rr_printf(\"[rr] createBoss\\n\");" + CR,
        "    rr_printf(\"[rr] title screen\\n\");" + CR,
        'title banner', CR)
s = rep(s,
        "    createBoss(stageSeed, stageRank, RR_STAGE / SAME_RANK_STAGE_NUM);" + CR +
        "    rr_printf(\"[rr] stage %d mode %d seed %d barrage %d" + BS + "n\"," + CR +
        "              RR_STAGE, mode, stageSeed, rr_barrage_count());",
        "    title_grid_init();" + CR +
        "    rr_init_title();                 /* 先起标题 + 演示（原版 initTitle） */" + CR +
        "    rr_printf(\"[rr] stage %d mode %d seed %d barrage %d" + BS + "n\"," + CR +
        "              RR_STAGE, mode, stageSeed, rr_barrage_count());",
        'init title', CR)

# 4) 每帧更新：按状态
s = rep(s,
        "        player_move(1);" + CR +
        "        moveBoss();" + CR +
        "        player_move_lasers();" + CR +
        "        moveShots();" + CR +
        "        foe_move_all(tick);" + CR +
        "        frag_move();" + CR +
        "        bg_move();" + CR +
        "        ta = blit2_hal_tick();",
        "        /* 原版 move()：TITLE 只跑 boss/foes/background；GAMEOVER 再加 frags；其余全跑 */" + CR +
        "        if (g_status == ST_INGAME || g_status == ST_CLEAR) {" + CR +
        "            player_move(1);" + CR +
        "            player_move_lasers();" + CR +
        "            moveShots();" + CR +
        "        }" + CR +
        "        moveBoss();" + CR +
        "        foe_move_all(tick);" + CR +
        "        frag_move();" + CR +
        "        bg_move();" + CR +
        "        g_shell_status = g_status;" + CR +
        "        g_foe_ship_hit = (g_status == ST_INGAME) ? player_foe_hit : 0;   /* 演示/结算不判定碰撞 */" + CR +
        "        ta = blit2_hal_tick();",
        'per-state update', CR)
save(p, s)
print('接线完成')
