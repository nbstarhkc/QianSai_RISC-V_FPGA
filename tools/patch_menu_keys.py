# -*- coding: utf-8 -*-
"""标题菜单键位改成单键确定（用户访谈确认）：
  KEY3(下) = 开始；KEY2(左)/KEY4(右) = 关卡 -1/+1；KEY1(上) = 切模式
串口的 回车/空格 = 开始、m = 切模式 仍然有效。
游戏内 KEY1..4 = 上/左/下/右 不变。
另：标题底部用点阵字提示 "KEY3=START"（可发现性）。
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
        return s.replace(o, n)
    print('  MISS:', label)
    return s


p = 'sim/frame_sim.c'
s, CR = load(p)

# 1) 把"组合键确认"换成"下键=开始"
old_keys = ("            /* ---- 板载 4 键（KEY1=上 KEY2=左 KEY3=下 KEY4=右，1=按下）并入输入 ---- */" + CR +
            "            {" + CR +
            "                static uint32_t kprev_raw = 0;" + CR +
            "                uint32_t kr = rr_keys();" + CR +
            "                static int kfill;" + CR +
            "                if (kr & 1u) kdy = -1;          /* KEY1 上 */" + CR +
            "                if (kr & 2u) kdx = -1;          /* KEY2 左 */" + CR +
            "                if (kr & 4u) kdy = 1;           /* KEY3 下 */" + CR +
            "                if (kr & 8u) kdx = 1;           /* KEY4 右 */" + CR +
            "                if (kr) kdir_tick = tick;       /* 按住=持续移动 */" + CR +
            "                /* 菜单里的确认/切模式：KEY1+KEY2 = 确认，KEY3+KEY4 = 切模式（4 键都有方向用途） */" + CR +
            "                if (g_status == ST_TITLE) {" + CR +
            "                    if ((kr & 3u) == 3u) { if (++kfill > 4) { g_in_btn = 1; kfill = -20; } }" + CR +
            "                    else kfill = 0;" + CR +
            "                    if ((kr & 12u) == 12u) g_in_btn2 = 1;" + CR +
            "                }" + CR +
            "                if (kr != kprev_raw) {          /* 按键变化打一行，方便核对接线 */" + CR +
            "                    kprev_raw = kr;" + CR +
            "                    if (g_status == ST_TITLE) rr_printf(\"[rr] keys %x" + BS + "n\", (unsigned)kr);" + CR +
            "                }" + CR +
            "            }" + CR)
new_keys = ("            /* ---- 板载 4 键并入输入。游戏内：KEY1=上 KEY2=左 KEY3=下 KEY4=右；" + CR +
            "             * 标题里改成单键确定（访谈确认）：KEY3(下)=开始、KEY2/KEY4=选关∓1、KEY1=切模式 ---- */" + CR +
            "            {" + CR +
            "                static uint32_t kr_prev = 0, kr_last = 0;" + CR +
            "                uint32_t kr = rr_keys();" + CR +
            "                uint32_t kr_edge = kr & ~kr_prev;      /* 新按下的位 */" + CR +
            "                kr_prev = kr;" + CR +
            "                if (g_status == ST_TITLE) {" + CR +
            "                    if (kr_edge & 4u) g_in_btn = 1;               /* KEY3 下 = 开始 */" + CR +
            "                    if (kr_edge & 1u) g_in_btn2 = 1;              /* KEY1 上 = 切模式 */" + CR +
            "                    if (kr_edge & 2u) { g_menu_dx = -1; }         /* KEY2 左 = 关卡 -1 */" + CR +
            "                    if (kr_edge & 8u) { g_menu_dx = 1; }          /* KEY4 右 = 关卡 +1 */" + CR +
            "                } else {" + CR +
            "                    if (kr & 1u) kdy = -1;          /* KEY1 上 */" + CR +
            "                    if (kr & 2u) kdx = -1;          /* KEY2 左 */" + CR +
            "                    if (kr & 4u) kdy = 1;           /* KEY3 下 */" + CR +
            "                    if (kr & 8u) kdx = 1;           /* KEY4 右 */" + CR +
            "                    if (kr) kdir_tick = tick;       /* 按住=持续移动 */" + CR +
            "                }" + CR +
            "                if (kr != kr_last) {            /* 按键变化打一行，方便核对接线 */" + CR +
            "                    kr_last = kr;" + CR +
            "                    rr_printf(\"[rr] keys %x" + BS + "n\", (unsigned)kr);" + CR +
            "                }" + CR +
            "            }" + CR)
s = rep(s, old_keys, new_keys, 'keys -> 单键确定', CR)

# 2) 标题菜单导航：只用 g_menu_dx（串口方向键仍走 g_in_dx/g_in_dy）
old_nav = ("                int bs = g_slcStg;" + CR +
           "                static int pdx, pdy;" + CR +
           "                if (g_in_dy > 0 && !pdy) {" + CR +
           "                    if (g_slcStg < STAGE_NUM - SAME_RANK_STAGE_NUM) g_slcStg += SAME_RANK_STAGE_NUM;" + CR +
           "                    else if (g_slcStg == QUIT_STAGE_NUM) g_slcStg = -MODE_NUM;" + CR +
           "                    else g_slcStg = QUIT_STAGE_NUM;" + CR +
           "                } else if (g_in_dy < 0 && !pdy) {" + CR +
           "                    if (g_slcStg >= 0) g_slcStg -= SAME_RANK_STAGE_NUM;" + CR +
           "                    else g_slcStg = QUIT_STAGE_NUM;" + CR +
           "                } else if (g_in_dx > 0 && !pdx) {" + CR +
           "                    if (g_slcStg >= 0) {" + CR +
           "                        if ((g_slcStg % SAME_RANK_STAGE_NUM) < SAME_RANK_STAGE_NUM - 1 &&" + CR +
           "                            g_slcStg != QUIT_STAGE_NUM) g_slcStg++;" + CR +
           "                    } else if (g_slcStg < -1) g_slcStg++;" + CR +
           "                } else if (g_in_dx < 0 && !pdx) {" + CR +
           "                    if (g_slcStg >= 0) {" + CR +
           "                        if ((g_slcStg % SAME_RANK_STAGE_NUM) > 0 && g_slcStg != QUIT_STAGE_NUM) g_slcStg--;" + CR +
           "                    } else if (g_slcStg > -MODE_NUM) g_slcStg--;" + CR +
           "                }" + CR +
           "                pdx = g_in_dx; pdy = g_in_dy;" + CR +
           "                if (g_slcStg != bs) { rr_title_demo(g_slcStg); g_titleCnt = 0; }" + CR)
new_nav = ("                int bs = g_slcStg;" + CR +
           "                static int pdx, pdy;" + CR +
           "                /* 板载键：KEY2/KEY4 = 关卡 ∓1（单键、不用组合） */" + CR +
           "                if (g_menu_dx > 0) { g_slcStg++; if (g_slcStg >= QUIT_STAGE_NUM) g_slcStg = QUIT_STAGE_NUM; }" + CR +
           "                else if (g_menu_dx < 0) { g_slcStg--; if (g_slcStg < 0) g_slcStg = 0; }" + CR +
           "                g_menu_dx = 0;" + CR +
           "                /* 串口方向键：保留原版格子导航 */" + CR +
           "                if (g_in_dy > 0 && !pdy) {" + CR +
           "                    if (g_slcStg < STAGE_NUM - SAME_RANK_STAGE_NUM) g_slcStg += SAME_RANK_STAGE_NUM;" + CR +
           "                    else if (g_slcStg == QUIT_STAGE_NUM) g_slcStg = -MODE_NUM;" + CR +
           "                    else g_slcStg = QUIT_STAGE_NUM;" + CR +
           "                } else if (g_in_dy < 0 && !pdy) {" + CR +
           "                    if (g_slcStg >= 0) g_slcStg -= SAME_RANK_STAGE_NUM;" + CR +
           "                    else g_slcStg = QUIT_STAGE_NUM;" + CR +
           "                } else if (g_in_dx > 0 && !pdx) {" + CR +
           "                    if (g_slcStg >= 0) {" + CR +
           "                        if ((g_slcStg % SAME_RANK_STAGE_NUM) < SAME_RANK_STAGE_NUM - 1 &&" + CR +
           "                            g_slcStg != QUIT_STAGE_NUM) g_slcStg++;" + CR +
           "                    } else if (g_slcStg < -1) g_slcStg++;" + CR +
           "                } else if (g_in_dx < 0 && !pdx) {" + CR +
           "                    if (g_slcStg >= 0) {" + CR +
           "                        if ((g_slcStg % SAME_RANK_STAGE_NUM) > 0 && g_slcStg != QUIT_STAGE_NUM) g_slcStg--;" + CR +
           "                    } else if (g_slcStg > -MODE_NUM) g_slcStg--;" + CR +
           "                }" + CR +
           "                pdx = g_in_dx; pdy = g_in_dy;" + CR +
           "                if (g_slcStg != bs) { rr_title_demo(g_slcStg); g_titleCnt = 0; }" + CR)
s = rep(s, old_nav, new_nav, 'menu nav 单键', CR)

# 3) g_menu_dx 定义
s = rep(s, "int g_in_dx, g_in_dy, g_in_btn, g_in_btn2;   /* UART 输入（板端主循环每帧更新） */",
        "int g_in_dx, g_in_dy, g_in_btn, g_in_btn2;   /* UART 输入（板端主循环每帧更新） */" + CR +
        "static int g_menu_dx;              /* 板载 KEY2/KEY4 在标题里的选关步进 */",
        'g_menu_dx decl', CR)

# 4) 标题底部提示 KEY3=START
s = rep(s, "    letter_string(mdChr[g_slcMode], mdChrX[g_slcMode], 455, 12, 0, 150, 150, 200);",
        "    letter_string(mdChr[g_slcMode], mdChrX[g_slcMode], 455, 12, 0, 150, 150, 200);" + CR +
        "    letter_string(\"KEY2/KEY4 SELECT  KEY3 START  KEY1 MODE\", 176, 452, 9, 0, 170, 170, 200);",
        'title hint', CR)
save(p, s)
print('标题键位（下键=开始）改完')
