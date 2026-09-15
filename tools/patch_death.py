# -*- coding: utf-8 -*-
"""补两块：
A) 自机受击/死亡/命数（原版 foe.cc 的碰撞检测 + ship.c 的 destroyShip/resetPlayer + attractmanager 的 left）
B) 标题画面 + 演示模式 + GAME OVER（原版 rr.c 的 TITLE/GAMEOVER 流程与 drawTitle/drawGameover）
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


# ---------------- A) player_sim.c：碰撞 / 死亡 / 命数 ----------------
p = 'sim/player_sim.c'
s, CR = load(p)
s = rep(s,
        "/* ship.c: moveShip 的无输入分支（本仿真没有方向键；按下位的模式分支照抄） */",
        "/* ---------------- 受击 / 死亡 / 命数（原版 foe.cc + ship.c + attractmanager.c） -------------" + CR +
        " * foe.cc:194  #define SHIP_HIT_WIDTH 300*300" + CR +
        " * ship.c:40   #define SHIP_INVINCIBLE_CNT_BASE 240" + CR +
        " * attractmanager.c:150  left = 2（initGameStateFirst）；标题演示时 left = -1" + CR +
        " */" + CR +
        "#define SHIP_INVINCIBLE_CNT_BASE 240" + CR +
        "#define SHIP_HIT_WIDTH 90000        /* 300*300 */" + CR +
        "#define GRZ_WIDTH_ 5000" + CR +
        "int shipUsed = 0;" + CR +
        "int lives = 2;                      /* 原版 left：残机 */" + CR +
        "int gameOver = 0;                   /* decrementShip() 返回 1 时置位，由壳切到 GAMEOVER */" + CR +
        "" + CR +
        "/* ship.c: resetPlayer（死亡后重置自机状态；注意不动 ship.pos） */" + CR +
        "static void player_reset_state(void)" + CR +
        "{" + CR +
        "    bonusScore = 10;" + CR +
        "    bomb = 3;" + CR +
        "    ship.grzInvCnt = ship.rollingCnt = ship.grzf = 0;" + CR +
        "    ship.grzWdt = GRZ_WIDTH_;" + CR +
        "    ship.absEng = 0;" + CR +
        "    ship.rfCnt = ship.rfMtrDec = 0;" + CR +
        "    ship.rfMtr = RF_METER_MAX;" + CR +
        "    ship.reflects = 0;" + CR +
        "}" + CR +
        "" + CR +
        "void foe_clear_zako(void);           /* foe.cc: clearFoesZako */" + CR +
        "" + CR +
        "/* ship.c: destroyShip（status != IN_GAME 的判断由壳负责） */" + CR +
        "void player_destroy(void)" + CR +
        "{" + CR +
        "    if (ship.invCnt > 0 || ship.grzInvCnt > 0) return;" + CR +
        "    frag_add_ship(Q((double)ship.x / FIELD_SCREEN_RATIO)," + CR +
        "                  Q(-(double)ship.y / FIELD_SCREEN_RATIO));" + CR +
        "    shipUsed++;" + CR +
        "    player_reset_state();" + CR +
        "    lives--;" + CR +
        "    if (lives < 0) {" + CR +
        "        gameOver = 1;" + CR +
        "    } else {" + CR +
        "        ship.invCnt = SHIP_INVINCIBLE_CNT_BASE;" + CR +
        "        foe_clear_zako();" + CR +
        "    }" + CR +
        "}" + CR +
        "" + CR +
        "int shots_foe_hit(Foe* fe);          /* shot_sim.c：IKA 吸收 / GW 反射 */" + CR +
        "" + CR +
        "/* foe.cc moveFoe 里的 子弹命中自机 那一段（整数运算逐字照抄，含同样的溢出行为） */" + CR +
        "int player_foe_hit(Foe* fe)" + CR +
        "{" + CR +
        "    int bmx = (fe->x - fe->px) >> 2, bmy = (fe->y - fe->py) >> 2;" + CR +
        "    int inaa = bmx * bmx + bmy * bmy;" + CR +
        "    if (inaa > 1) {" + CR +
        "        int sox = (ship.x - fe->px) >> 2, soy = (ship.y - fe->py) >> 2;" + CR +
        "        int inab = bmx * sox + bmy * soy;" + CR +
        "        if (inab > 0 && inab < inaa) {" + CR +
        "            int hd = sox * sox + soy * soy - inab * inab / inaa / inaa;" + CR +
        "            if (hd >= 0 && hd < SHIP_HIT_WIDTH) {" + CR +
        "                player_destroy();" + CR +
        "                return 1;                 /* 这颗弹被吃掉（原版 removeFoe） */" + CR +
        "            }" + CR +
        "        }" + CR +
        "    }" + CR +
        "    return shots_foe_hit(fe);" + CR +
        "}" + CR +
        "" + CR +
        "/* ship.c: moveShip 的无输入分支（本仿真没有方向键；按下位的模式分支照抄） */",
        'collision + death', CR)
# player_init 里把命数/标志复位（原版 initGameStateFirst）
s = rep(s,
        "    laserAdded = 0;" + CR + "    ikaBtn2f = 0;" + CR + "}",
        "    laserAdded = 0;" + CR + "    ikaBtn2f = 0;" + CR +
        "    ship.invCnt = SHIP_INVINCIBLE_CNT_BASE;   /* 开局给一段无敌 */" + CR +
        "}",
        'player_init invCnt', CR)
save(p, s)

p = 'sim/player_sim.h'
s, CR = load(p)
s = rep(s, "void player_set_input(int dx, int dy, int shoot);",
        "void player_set_input(int dx, int dy, int shoot);" + CR +
        "/* 受击/死亡/命数（原版 foe.cc + ship.c + attractmanager.c 的口径） */" + CR +
        "void player_destroy(void);          /* destroyShip：无敌期内无效；掉命、清弹、可能 gameOver */" + CR +
        "int  player_foe_hit(Foe* fe);       /* 子弹×自机 碰撞 + IKA/GW 分支；1 = 吃掉这颗弹 */" + CR +
        "extern int shipUsed, lives, gameOver;",
        'player death decls', CR)
save(p, s)

# ---------------- A) foe_sim.c：clearFoesZako ----------------
p = 'sim/foe_sim.c'
s, CR = load(p)
s = rep(s, "int (*g_foe_ship_hit)(Foe* fe) = 0;   /* IKA/GW 的 foe×自机 交互（见 foe_sim.h） */",
        "int (*g_foe_ship_hit)(Foe* fe) = 0;   /* foe×自机 交互（碰撞 + IKA/GW，见 foe_sim.h） */" + CR +
        "" + CR +
        "/* foe.cc: clearFoesZako —— 清掉所有非 battery 的 foe（自机死亡后放清屏弹） */" + CR +
        "void foe_clear_zako(void)" + CR +
        "{" + CR +
        "    int i;" + CR +
        "    for (i = 0; i < FOE_MAX; i++) {" + CR +
        "        Foe* fe = &foes[i];" + CR +
        "        if (fe->spc == NOT_EXIST || fe->spc == BATTERY) continue;" + CR +
        "        foe_remove_forced(fe);" + CR +
        "    }" + CR +
        "}",
        'foe_clear_zako', CR)
save(p, s)
p = 'sim/foe_sim.h'
s, CR = load(p)
s = rep(s, "void foe_remove_forced(Foe* fe);",
        "void foe_remove_forced(Foe* fe);" + CR +
        "void foe_clear_zako(void);       /* foe.cc: clearFoesZako（清非 battery 弹） */",
        'foe_clear_zako decl', CR)
save(p, s)
print('A 部分完成')
