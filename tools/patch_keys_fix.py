# -*- coding: utf-8 -*-
"""1) 绑板载按键（GPIO 0xf8015000，低有效，KEY1=上 KEY2=左 KEY3=下 KEY4=右，照邻居 ecs.c 的约定）
2) 机翼/方块的 alpha 照原版 drawSquare 的 64（我原来给 255，亮了 4 倍）
3) 把 scanout 的欠载计数/帧数打进日志（闪烁的直接证据）"""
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


# 1) 板载按键读取
p = 'firmware/rr_board.c'
s, CR = load(p)
s = rep(s, "int rr_uart_getc(void)",
        "/* 板载 4 个按键：GPIO0 数据寄存器，低有效（1 = 按下）。" + CR +
        " * 约定照邻居 board/firmware/ecs.c：KEY1=上 KEY2=左 KEY3=下 KEY4=右。 */" + CR +
        "uint32_t rr_keys(void)" + CR +
        "{" + CR +
        "    return (~RR_REG(0xf8015000u)) & 0xfu;" + CR +
        "}" + CR +
        "" + CR +
        "int rr_uart_getc(void)",
        'rr_keys', CR)
save(p, s)
p = 'firmware/rr_board.h'
s, CR = load(p)
s = rep(s, "int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */",
        "int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */" + CR +
        "uint32_t rr_keys(void);          /* 板载 4 键：bit0..3 = KEY1..4（1=按下） */",
        'rr_keys decl', CR)
save(p, s)

# 2) 机翼 alpha：原版 drawSquare 是 glColor4ub(r,g,b,64)
p = 'sim/draw2_sim.c'
s, CR = load(p)
s = rep(s, "        emit_cell(tri, vx[0], vy[0], ax, bx, ay, by, 255, AF_ADD, -1);",
        "        /* 原版 screen.c drawSquare: glColor4ub(r,g,b,64) —— 填充只有 25% alpha。" + CR +
        "         * 这里原来给 255，实物上亮了 4 倍。 */" + CR +
        "        emit_cell(tri, vx[0], vy[0], ax, bx, ay, by, 64, AF_ADD, -1);",
        'wing alpha 64', CR)
save(p, s)

# 3) 主循环：按键合并 + scanout 欠载诊断
p = 'sim/frame_sim.c'
s, CR = load(p)
s = rep(s, "            player_set_input(kdx, kdy, kshoot);" + CR +
           "            g_in_dx = kdx; g_in_dy = kdy; g_in_btn = kbtn && !kprev; kprev = kbtn; kbtn = 0;" + CR +
           "            g_in_btn2 = kbtn2 && !kprev2; kprev2 = kbtn2; kbtn2 = 0;" + CR,
        "            /* ---- 板载 4 键（KEY1=上 KEY2=左 KEY3=下 KEY4=右，1=按下）并入输入 ---- */" + CR +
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
        "                    if (g_status == ST_TITLE) rr_printf(\"[rr] keys %x\\n\", (unsigned)kr);" + CR +
        "                }" + CR +
        "            }" + CR +
        "            player_set_input(kdx, kdy, kshoot);" + CR +
        "            g_in_dx = kdx; g_in_dy = kdy;" + CR +
        "            if (kbtn && !kprev) g_in_btn = 1; kprev = kbtn; kbtn = 0;" + CR +
        "            if (kbtn2 && !kprev2) g_in_btn2 = 1; kprev2 = kbtn2; kbtn2 = 0;" + CR,
        'keys merge', CR)
# scanout 欠载/帧数进日志
s = rep(s, '            rr_printf("[rr] tick %d st %d lives %d ship(%d,%d) cmds %d cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms' + BS + 'n",',
        '            rr_printf("[rr] tick %d st %d lives %d ship(%d,%d) cmds %d cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u' + BS + 'n",',
        'tick print + uf/fr', CR)
s = rep(s, "                      (unsigned)blit2_slow_ms);",
        "                      (unsigned)blit2_slow_ms," + CR +
        "                      (unsigned)blit2_hal_read(SCANOUT_APB_BASE + 0x18u),   /* scanout 欠载计数 */" + CR +
        "                      (unsigned)blit2_hal_read(SCANOUT_APB_BASE + 0x14u));  /* scanout 帧数 */",
        'uf/fr args', CR)
save(p, s)
print('三处补丁完成')
