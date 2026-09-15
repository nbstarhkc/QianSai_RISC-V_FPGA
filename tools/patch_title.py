# -*- coding: utf-8 -*-
"""B) 标题画面 + 演示模式 + GAME OVER + STAGE_CLEAR，接到板端主循环。
照原版 rr.c 的 TITLE / IN_GAME / STAGE_CLEAR / GAMEOVER 与 attractmanager.c 的
drawTitle / drawGameover / moveGameover。"""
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


# ---- draw2: 标题 logo（原版 drawTitleBoard 把 title 贴到 350..470 x 78..114） ----
p = 'sim/draw2_sim.c'
s, CR = load(p)
s = rep(s, "void d2_box(float x, float y, float width, float height, int r, int g, int b)",
        "/* rr.c drawTitleBoard：把 title 贴图铺到 (350,78)-(470,114) 那块矩形。 */" + CR +
        "void d2_title_logo(int x0, int y0, int x1, int y1)" + CR +
        "{" + CR +
        "    const D2Cell* c = d2_cell(\"title\");" + CR +
        "    float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;" + CR +
        "    float sx, sy;" + CR +
        "    if (!c || c->w <= 0 || c->h <= 0) return;" + CR +
        "    sx = (float)(x1 - x0) / (float)c->w;" + CR +
        "    sy = (float)(y1 - y0) / (float)c->h;" + CR +
        "    emit_cell(c, cx, cy, sx, 0.0f, 0.0f, sy, 255, AF_ADD, -1);" + CR +
        "}" + CR +
        "" + CR +
        "void d2_box(float x, float y, float width, float height, int r, int g, int b)",
        'd2_title_logo', CR)
save(p, s)
p = 'sim/draw2_sim.h'
s, CR = load(p)
s = rep(s, "void d2_box(float x, float y, float width, float height, int r, int g, int b);",
        "void d2_box(float x, float y, float width, float height, int r, int g, int b);" + CR +
        "void d2_title_logo(int x0, int y0, int x1, int y1);   /* 标题 logo（原版 drawTitleBoard） */",
        'd2_title_logo decl', CR)
save(p, s)

# ---- frame_sim: 板端主循环的状态机 ----
p = 'sim/frame_sim.c'
s, CR = load(p)

# 1) 在 rr_game_main 之前插入标题/游戏结束的绘制与状态辅助
s = rep(s,
        "int rr_game_main(void)" + CR +
        "{" + CR +
        "    int tick, i;" + CR +
        "    double bs[3] = { 0.4, 0.36, 0.3 };" + CR,
        "/* ---------------- 壳：TITLE / IN_GAME / GAMEOVER / STAGE_CLEAR ----------------" + CR +
        " * 照 rr.c 的 status 机与 attractmanager.c 的标题菜单/结算画面。 */" + CR +
        "#define ST_TITLE     0" + CR +
        "#define ST_INGAME    1" + CR +
        "#define ST_GAMEOVER  2" + CR +
        "#define ST_CLEAR     3" + CR +
        "#define STG_BOX_SIZE 21" + CR +
        "#define STG_BOX_NUM  (MODE_NUM + STAGE_NUM + 1)" + CR +
        "#define QUIT_STAGE_NUM STAGE_NUM" + CR +
        "static int g_status = ST_TITLE, g_slcStg, g_slcMode = RR_MODE;" + CR +
        "static int g_goCnt, g_clearCnt, g_titleCnt, g_demoStg;" + CR +
        "static int g_stageX[STG_BOX_NUM], g_stageY[STG_BOX_NUM];" + CR +
        "" + CR +
        "static void title_grid_init(void)      /* attractmanager.c: initAttractManager */" + CR +
        "{" + CR +
        "    int i, j, x, y, s = 0;" + CR +
        "    y = 172;" + CR +
        "    for (i = 0; i < 12; i++, y += (int)(STG_BOX_SIZE * 1.2f)) {" + CR +
        "        x = 180;" + CR +
        "        if (i < 11) {" + CR +
        "            for (j = 0; j < SAME_RANK_STAGE_NUM; j++, s++, x += (int)(STG_BOX_SIZE * 1.2f)) {" + CR +
        "                g_stageX[s] = x; g_stageY[s] = y;" + CR +
        "            }" + CR +
        "        } else { g_stageX[s] = x; g_stageY[s] = y; }" + CR +
        "    }" + CR +
        "}" + CR +
        "" + CR +
        "/* attractmanager.c: drawTitle（格子 + 选中框呼吸 + 标题 logo + 文字） */" + CR +
        "static void title_draw(void)" + CR +
        "{" + CR +
        "    static const char* mdChr[4] = { \"NORMAL MODE\", \"PSY MODE\", \"IKA MODE\", \"GW MODE\" };" + CR +
        "    static const int mdChrX[4] = { 270, 330, 330, 350 };" + CR +
        "    int i, r, g, b, sx, sy;" + CR +
        "    d2_title_logo(350, 78, 470, 114);" + CR +
        "    for (i = -MODE_NUM; i < STAGE_NUM + 1; i++) {" + CR +
        "        if (i < 0) {" + CR +
        "            if (4 + i == g_slcMode) { r = 100; g = 100; b = 240; } else { r = 150; g = 150; b = 200; }" + CR +
        "        } else if (i < QUIT_STAGE_NUM) { r = 210; g = 210; b = 240; }" + CR +
        "        else { r = 210; g = 210; b = 240; }" + CR +
        "        sx = g_stageX[i + MODE_NUM]; sy = g_stageY[i + MODE_NUM];" + CR +
        "        if (i == g_slcStg) {" + CR +
        "            int sz = STG_BOX_SIZE * 3 / 2;" + CR +
        "            if (g_titleCnt < 16) sz = sz * g_titleCnt / 16;" + CR +
        "            d2_box((float)sx, (float)sy, sz / 2.0f, sz / 2.0f, r, g, b);" + CR +
        "            if (i < 0) letter_draw(10 + MODE_NUM + i, sx, sy, sz * 3 / 10, 0, 150, 150, 240);" + CR +
        "            else if (i < QUIT_STAGE_NUM) num_draw_center(i + 1, sx + sz / 2, sy, sz / 4, 210, 210, 240);" + CR +
        "            else letter_draw('Q' - 'A' + 10, sx, sy, sz * 3 / 10, 0, 210, 210, 240);" + CR +
        "        } else {" + CR +
        "            d2_box((float)sx, (float)sy, STG_BOX_SIZE / 4.0f, STG_BOX_SIZE / 4.0f," + CR +
        "                   r * 2 / 3, g * 2 / 3, b * 2 / 3);" + CR +
        "        }" + CR +
        "    }" + CR +
        "    letter_string(mdChr[g_slcMode], mdChrX[g_slcMode], 455, 12, 0, 150, 150, 200);" + CR +
        "}" + CR +
        "" + CR +
        "/* attractmanager.c: drawGameover（文字从上方滑入，配色一致） */" + CR +
        "static void gameover_draw(void)" + CR +
        "{" + CR +
        "    int y = (g_goCnt < 128) ? (160 * g_goCnt / 128) : 160;" + CR +
        "    letter_string(\"GAME OVER\", 184, y, 20, 0, 180, 180, 220);" + CR +
        "}" + CR +
        "" + CR +
        "int rr_game_main(void)" + CR +
        "{" + CR +
        "    int tick, i;" + CR +
        "    double bs[3] = { 0.4, 0.36, 0.3 };" + CR,
        'shell state + title draw', CR)

# 2) 主循环：状态机
s = rep(s,
        "        /* UART 按键输入（WASD / hjkl / 方向键转义序列）：喂给自机的移动 */" + CR +
        "        {" + CR +
        "            static int kdx, kdy, kshoot = 1;" + CR +
        "            int ch, n;" + CR +
        "            for (n = 0; n < 16; n++) {" + CR +
        "                ch = rr_uart_getc();" + CR +
        "                if (ch < 0) break;" + CR +
        "                if (ch == 0x1b) { kdx = kdy = 0; continue; }   /* 方向键：按一次动一帧 */" + CR +
        "                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') kdx = -1;" + CR +
        "                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') kdx = 1;" + CR +
        "                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') kdy = -1;" + CR +
        "                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') kdy = 1;" + CR +
        "                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;" + CR +
        "                else if (ch == '.') { kdx = kdy = 0; }" + CR +
        "            }" + CR +
        "            player_set_input(kdx, kdy, kshoot);" + CR +
        "        }" + CR,
        "        /* UART 按键：WASD/hjkl 移动，空格切换射击，回车/空格 在标题里开始游戏 */" + CR +
        "        {" + CR +
        "            static int kdx, kdy, kshoot = 1, kbtn = 0, kprev = 0;" + CR +
        "            int ch, n;" + CR +
        "            for (n = 0; n < 16; n++) {" + CR +
        "                ch = rr_uart_getc();" + CR +
        "                if (ch < 0) break;" + CR +
        "                if (ch == 0x1b) { kdx = kdy = 0; continue; }" + CR +
        "                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') kdx = -1;" + CR +
        "                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') kdx = 1;" + CR +
        "                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') kdy = -1;" + CR +
        "                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') kdy = 1;" + CR +
        "                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;" + CR +
        "                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;" + CR +
        "                else if (ch == '.') { kdx = kdy = 0; }" + CR +
        "            }" + CR +
        "            player_set_input(kdx, kdy, kshoot);" + CR +
        "            g_in_dx = kdx; g_in_dy = kdy; g_in_btn = kbtn && !kprev; kprev = kbtn; kbtn = 0;" + CR +
        "        }" + CR +
        "        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */" + CR +
        "        switch (g_status) {" + CR +
        "        case ST_TITLE:" + CR +
        "            if (g_in_btn) {                       /* 原版：按钮开始（QUIT 格则忽略） */" + CR +
        "                if (g_slcStg >= 0 && g_slcStg < QUIT_STAGE_NUM) {" + CR +
        "                    rr_begin_stage(g_slcStg, g_slcMode);" + CR +
        "                    g_status = ST_INGAME;" + CR +
        "                }" + CR +
        "            } else {" + CR +
        "                /* 原版 moveTitleMenu：上下左右在格子上移动；演示一直在跑 */" + CR +
        "                extern int g_in_dx, g_in_dy;" + CR +
        "                static int pdx, pdy;" + CR +
        "                if (g_in_dx != pdx) {" + CR +
        "                    if (g_in_dx > 0 && g_slcStg >= 0 && g_slcStg < QUIT_STAGE_NUM &&" + CR +
        "                        (g_slcStg % SAME_RANK_STAGE_NUM) < SAME_RANK_STAGE_NUM - 1) g_slcStg++;" + CR +
        "                    else if (g_in_dx < 0 && g_slcStg >= 0 && g_slcStg < QUIT_STAGE_NUM &&" + CR +
        "                             (g_slcStg % SAME_RANK_STAGE_NUM) > 0) g_slcStg--;" + CR +
        "                }" + CR +
        "                if (g_in_dy != pdy) {" + CR +
        "                    if (g_in_dy > 0) {" + CR +
        "                        if (g_slcStg < QUIT_STAGE_NUM - SAME_RANK_STAGE_NUM) g_slcStg += SAME_RANK_STAGE_NUM;" + CR +
        "                        else g_slcStg = QUIT_STAGE_NUM;" + CR +
        "                    } else if (g_slcStg >= 0) {" + CR +
        "                        g_slcStg -= SAME_RANK_STAGE_NUM;" + CR +
        "                        if (g_slcStg < 0) g_slcStg = QUIT_STAGE_NUM;" + CR +
        "                    }" + CR +
        "                }" + CR +
        "                pdx = g_in_dx; pdy = g_in_dy;" + CR +
        "            }" + CR +
        "            g_titleCnt++;" + CR +
        "            break;" + CR +
        "        case ST_INGAME:" + CR +
        "            if (gameOver) { g_status = ST_GAMEOVER; g_goCnt = 0; }" + CR +
        "            else if (boss.state >= DESTROIED_END) { g_status = ST_CLEAR; g_clearCnt = 0; }" + CR +
        "            break;" + CR +
        "        case ST_GAMEOVER:" + CR +
        "            if (g_goCnt > 900 || (g_goCnt > 128 && g_in_btn)) {" + CR +
        "                rr_init_title();" + CR +
        "                g_status = ST_TITLE;" + CR +
        "            }" + CR +
        "            g_goCnt++;" + CR +
        "            break;" + CR +
        "        case ST_CLEAR:" + CR +
        "            if (g_clearCnt > 150 || (g_clearCnt > 60 && g_in_btn)) {" + CR +
        "                rr_init_title();" + CR +
        "                g_status = ST_TITLE;" + CR +
        "            }" + CR +
        "            g_clearCnt++;" + CR +
        "            break;" + CR +
        "        }" + CR,
        'state machine', CR)
save(p, s)
print('B 部分（骨架）完成')
