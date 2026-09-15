# -*- coding: utf-8 -*-
"""修三处在板上试出来的问题：
1) 瞄准：原版是 getPlayerDeg(foe->pos)，移植时用的是写死的 g_aim_fix=90°；
   runner->user 就是开火的 Foe，直接算 getDeg(ship - foe)。
2) 移动：原版 moveShip 的 pad->shipMv[8] 那段没移植，ship.x/y 从来没被改过。
   加一个输入接口（板端由 UART 按键喂，PC 端保持不动以便与参考对拍）。
3) 卡死：给两个等待循环加看门狗，每 2 s 打出 DONE/TARGET/STATUS，用来定位卡在哪。
"""
import io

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


# ---------------- 1) 真瞄准 ----------------
p = 'sim/foe_sim.c'
s, CR = load(p)
s = rep(s, "#include \"foe_sim.h\"",
        "#include \"foe_sim.h\"\n#include \"player_sim.h\"   /* 瞄准要用 ship 的位置（原版 getPlayerDeg） */",
        'include player_sim.h', CR)
s = rep(s,
        "static fix_t cb_aim_direction(BmlRunner* r) { (void)r; return g_aim_fix; }",
        "/* foe.cc: getPlayerDeg(x,y) = getDeg(ship.pos - (x,y)) —— 瞄准的是自机，\n"
        " * 不是固定方向。r->user 就是开火的那个 Foe（runner_setup 里绑的）。 */\n"
        "static fix_t cb_aim_direction(BmlRunner* r)\n"
        "{\n"
        "    Foe* fe = (Foe*)r->user;\n"
        "    return foe_unit_to_deg(get_deg(ship.x - fe->x, ship.y - fe->y));\n"
        "}",
        'aim = ship - foe', CR)
save(p, s)

# ---------------- 2) 移动输入 ----------------
p = 'sim/player_sim.c'
s, CR = load(p)
s = rep(s,
        "static int ikaBtn2f = 0;    /* ship.c 的 btn2f：初始 0，松开一次才允许换色 */",
        "static int ikaBtn2f = 0;    /* ship.c 的 btn2f：初始 0，松开一次才允许换色 */\n"
        "\n"
        "/* ---- 输入层（原版 ship.c 的 getPadState -> shipMv[8] 那段） ----\n"
        " * PC 仿真保持 dx=dy=0（自机不动，与之前的对拍口径一致）；板端每帧由 UART 按键喂。 */\n"
        "#define SHIP_FIELD_WIDTH 1024\n"
        "#define SHIP_SCREEN_EDGE_WIDTH 3\n"
        "static int shipMv[8][2] = {\n"
        "    { 0, -256 }, { 181, -181 }, { 256, 0 }, { 181, 181 },\n"
        "    { 0, 256 }, { -181, 181 }, { -256, 0 }, { -181, -181 },\n"
        "};\n"
        "static int g_in_dx, g_in_dy;    /* -1/0/+1，屏幕方向：+x 右，+y 下 */\n"
        "static int g_in_shoot = 1;\n"
        "\n"
        "void player_set_input(int dx, int dy, int shoot)\n"
        "{\n"
        "    g_in_dx = dx; g_in_dy = dy; g_in_shoot = shoot;\n"
        "}",
        'input state', CR)

s = rep(s,
        "    if (mode == NORMAL_MODE || mode == PSY_MODE) {\n"
        "        if (shoot) { player_add_laser(); ship.laserCnt++; }\n"
        "        else ship.laserCnt = 0;\n"
        "    } else {\n"
        "        ship.laserCnt = 0;\n"
        "    }",
        "    shoot = g_in_shoot;      /* 板端由 UART 按键决定，PC 端默认常按 */\n"
        "    /* ship.c: moveShip 的方向映射（pad -> sd -> shipMv[sd]） */\n"
        "    {\n"
        "        int sd = -1;\n"
        "        if (g_in_dx > 0) sd = 2;\n"
        "        if (g_in_dx < 0) sd = 6;\n"
        "        if (g_in_dy > 0) {\n"
        "            switch (sd) { case 2: sd = 3; break; case 6: sd = 5; break; default: sd = 4; break; }\n"
        "        }\n"
        "        if (g_in_dy < 0) {\n"
        "            switch (sd) { case 2: sd = 1; break; case 6: sd = 7; break; default: sd = 0; break; }\n"
        "        }\n"
        "        if (sd >= 0) {\n"
        "            ship.x += (ship.speed * shipMv[sd][0]) >> 8;\n"
        "            ship.y += (ship.speed * shipMv[sd][1]) >> 8;\n"
        "            if (ship.x < -FIELD_WIDTH_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)\n"
        "                ship.x = -FIELD_WIDTH_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;\n"
        "            else if (ship.x > FIELD_WIDTH_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)\n"
        "                ship.x = FIELD_WIDTH_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;\n"
        "            if (ship.y < -FIELD_HEIGHT_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)\n"
        "                ship.y = -FIELD_HEIGHT_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;\n"
        "            else if (ship.y > FIELD_HEIGHT_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)\n"
        "                ship.y = FIELD_HEIGHT_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;\n"
        "        }\n"
        "    }\n"
        "    if (mode == NORMAL_MODE || mode == PSY_MODE) {\n"
        "        if (shoot) { player_add_laser(); ship.laserCnt++; }\n"
        "        else ship.laserCnt = 0;\n"
        "    } else {\n"
        "        ship.laserCnt = 0;\n"
        "    }",
        'movement in player_move', CR)
save(p, s)

p = 'sim/player_sim.h'
s, CR = load(p)
s = rep(s, "void player_move(int shoot);",
        "void player_move(int shoot);\n"
        "/* 输入：dx/dy ∈ {-1,0,1}（屏幕方向，+y 向下），shoot=1 表示按住射击键。\n"
        " * 不调用则保持 PC 仿真的老行为（不动 + 常按射击）。 */\n"
        "void player_set_input(int dx, int dy, int shoot);",
        'player_set_input decl', CR)
save(p, s)

# ---------------- 3) 看门狗 + UART 输入 ----------------
p = 'firmware/rr_board.c'
s, CR = load(p)
s = rep(s,
        "void blit2_wait_idle(void)\n"
        "{\n"
        "    while (BL2_RD(BL2_STATUS) & 1u) { }          /* status.busy */\n"
        "}",
        "/* 等待循环里的看门狗：每 2 s 打一行状态，用来定位\"卡在哪一步\"。 */\n"
        "static void wd_line(const char* tag, uint32_t t0, uint32_t extra)\n"
        "{\n"
        "    rr_printf(\"[rr] STUCK in %s: %u ms  status=%x done=%x expect=%x extra=%x\\n\",\n"
        "              tag, (unsigned)((blit2_hal_tick() - t0) / 100000u),\n"
        "              (unsigned)BL2_RD(BL2_STATUS), (unsigned)BL2_RD(BL2_DESC_DONE),\n"
        "              (unsigned)g_done_expect, (unsigned)extra);\n"
        "}\n"
        "\n"
        "void blit2_wait_idle(void)\n"
        "{\n"
        "    uint32_t t0 = blit2_hal_tick();\n"
        "    uint32_t next = t0;\n"
        "    while (BL2_RD(BL2_STATUS) & 1u) {            /* status.busy */\n"
        "        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line(\"wait_idle\", t0, 0); }\n"
        "    }\n"
        "}",
        'wait_idle watchdog', CR)

s = rep(s,
        "    uint32_t t0 = blit2_hal_tick();\n"
        "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) { }\n"
        "    blit2_slow_ms = (uint32_t)((blit2_hal_tick() - t0) / 100000u);",
        "    uint32_t t0 = blit2_hal_tick();\n"
        "    uint32_t next = t0;\n"
        "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {\n"
        "        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line(\"ring_wait\", t0, target); }\n"
        "    }\n"
        "    blit2_slow_ms = (uint32_t)((blit2_hal_tick() - t0) / 100000u);",
        'ring_wait watchdog', CR)

s = rep(s,
        "uint32_t blit2_fb(int which) { return which ? FB1_BASE : FB0_BASE; }",
        "uint32_t blit2_fb(int which) { return which ? FB1_BASE : FB0_BASE; }\n"
        "\n"
        "/* UART0 非阻塞读一个字节（寄存器布局照 board/firmware/boot.c：\n"
        " * +0 = 数据，+4 的 [31:24] = RX 非空、[23:16] = TX 可写）。返回 -1 表示没有数据。 */\n"
        "int rr_uart_getc(void)\n"
        "{\n"
        "    if (((RR_REG(RR_UART + 4u) >> 24) & 0xffu) == 0u) return -1;\n"
        "    return (int)(RR_REG(RR_UART) & 0xffu);\n"
        "}",
        'uart_getc', CR)
save(p, s)

p = 'firmware/rr_board.h'
s, CR = load(p)
s = rep(s, "uint32_t blit2_hal_tick(void);",
        "uint32_t blit2_hal_tick(void);\n"
        "int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */",
        'uart_getc decl', CR)
save(p, s)
print('patch done')
