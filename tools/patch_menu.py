# -*- coding: utf-8 -*-
"""标题菜单照原版 moveTitleMenu 补齐（模式格可选、松开锁存、换格重起演示），
并把默认选中关设成密集关（stage 16，峰值 1225 个弹命令）做性能展示。"""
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

# 1) 演示初始化 = 原版 initTitleStage（跟随选中关；mode 格用 stage 0 / rank 0）
s = rep(s,
        "/* 回标题 + 起演示：原版 initTitle（left = -1、演示关卡、只跑 boss/foes/background） */",
        "/* 原版 attractmanager.c: initTitleStage(stg) —— 演示用的关卡；stg<0（模式格）按 0 处理 */" + CR +
        "static void rr_title_demo(int stg)" + CR +
        "{" + CR +
        "    int s_ = (stg < 0 || stg >= STAGE_NUM) ? 0 : stg;" + CR +
        "    mode = g_slcMode;" + CR +
        "    foe_init(); frag_init(); initShots();" + CR +
        "    player_init(mode);" + CR +
        "    init_stage_state(s_);" + CR +
        "    createBoss(stageSeed, stageRank, s_ / SAME_RANK_STAGE_NUM);" + CR +
        "    g_demoStg = s_;" + CR +
        "}" + CR +
        "" + CR +
        "/* 回标题 + 起演示：原版 initTitle（left = -1、演示关卡、只跑 boss/foes/background） */",
        'rr_title_demo', CR)

# 2) rr_init_title 用 rr_title_demo，并默认选密集关
s = rep(s,
        "    g_slcMode = RR_MODE; g_slcStg = RR_STAGE; g_demoStg = 0;" + CR +
        "    lives = -1;" + CR +
        "    foe_init(); frag_init(); initShots();" + CR +
        "    player_init(g_slcMode);" + CR +
        "    init_stage_state(g_demoStg);" + CR +
        "    createBoss(stageSeed, stageRank, g_demoStg / SAME_RANK_STAGE_NUM);",
        "    g_slcMode = RR_MODE;" + CR +
        "    g_slcStg = RR_TITLE_DEFAULT_STAGE;      /* 默认选中密集关，演示也跑它 */" + CR +
        "    lives = -1;" + CR +
        "    rr_title_demo(g_slcStg);",
        'rr_init_title uses demo', CR)

# 3) 菜单：照原版 moveTitleMenu（含模式格与换格重起演示）
old_menu = ("            } else {" + CR +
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
            "            }" + CR)
new_menu = ("            } else {" + CR +
            "                /* 原版 moveTitleMenu：方向键在格子上移动（含模式格），换格重起演示 */" + CR +
            "                int bs = g_slcStg;" + CR +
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
            "                if (g_slcStg != bs) { rr_title_demo(g_slcStg); g_titleCnt = 0; }" + CR +
            "                if (g_in_btn2) {          /* 原版 PAD_BUTTON2：循环切模式 */" + CR +
            "                    g_slcMode = (g_slcMode + 1) % MODE_NUM;" + CR +
            "                    rr_title_demo(g_slcStg);" + CR +
            "                    g_titleCnt = 0;" + CR +
            "                }" + CR +
            "            }" + CR)
s = rep(s, old_menu, new_menu, 'menu (原版 moveTitleMenu)', CR)

# 4) 按钮 1 的语义照原版：模式格切模式 / QUIT / 开打
s = rep(s,
        "            if (g_in_btn) {                       /* 原版：按钮开始（QUIT 格则忽略） */" + CR +
        "                if (g_slcStg >= 0 && g_slcStg < QUIT_STAGE_NUM) {" + CR +
        "                    rr_begin_stage(g_slcStg, g_slcMode);" + CR +
        "                    g_status = ST_INGAME;" + CR +
        "                }" + CR +
        "            } else {",
        "            if (g_in_btn) {                       /* 原版 moveTitleMenu 的 PAD_BUTTON1 分支 */" + CR +
        "                if (g_slcStg == QUIT_STAGE_NUM) {" + CR +
        "                    rr_init_title();              /* 原版 quitLast：本移植里就重起演示 */" + CR +
        "                } else if (g_slcStg < 0) {" + CR +
        "                    g_slcMode = MODE_NUM + g_slcStg;   /* 选的是模式格：切模式 */" + CR +
        "                    rr_title_demo(g_slcStg);" + CR +
        "                } else {" + CR +
        "                    rr_begin_stage(g_slcStg, g_slcMode);" + CR +
        "                    g_status = ST_INGAME;" + CR +
        "                }" + CR +
        "            } else {",
        'button1 semantics', CR)

# 5) 输入：加 button2（模式切换）边沿
s = rep(s,
        "                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;" + CR,
        "                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;" + CR +
        "                else if (ch == 'm' || ch == 'M') kbtn2 = 1;" + CR,
        'm key = button2', CR)
s = rep(s,
        "            static int kdx, kdy, kshoot = 1, kbtn = 0, kprev = 0;" + CR,
        "            static int kdx, kdy, kshoot = 1, kbtn = 0, kprev = 0, kbtn2 = 0, kprev2 = 0;" + CR,
        'kbtn2 decl', CR)
s = rep(s,
        "            g_in_dx = kdx; g_in_dy = kdy; g_in_btn = kbtn && !kprev; kprev = kbtn; kbtn = 0;" + CR,
        "            g_in_dx = kdx; g_in_dy = kdy; g_in_btn = kbtn && !kprev; kprev = kbtn; kbtn = 0;" + CR +
        "            g_in_btn2 = kbtn2 && !kprev2; kprev2 = kbtn2; kbtn2 = 0;" + CR,
        'kbtn2 edge', CR)
s = rep(s, "int g_in_dx, g_in_dy, g_in_btn;     /* UART 输入状态（板端主循环每帧更新） */",
        "int g_in_dx, g_in_dy, g_in_btn, g_in_btn2;   /* UART 输入（板端主循环每帧更新） */" + CR +
        "#ifndef RR_TITLE_DEFAULT_STAGE" + CR +
        "#define RR_TITLE_DEFAULT_STAGE 16    /* 默认选中关：stage 16 是弹幕最密的展示关 */" + CR +
        "#endif",
        'g_in_btn2 + default stage', CR)
save(p, s)
print('菜单/模式/默认关 完成')
