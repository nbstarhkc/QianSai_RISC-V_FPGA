# -*- coding: utf-8 -*-
"""补齐：wd_line + submit 的看门狗版 wait_idle（blit2_wait_idle 在共享的 blit2.c 里，
不动它），以及主循环接 UART 按键输入 + 循环心跳。"""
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


p = 'firmware/rr_board.c'
s, CR = load(p)
s = rep(s,
        "/* 敲门铃（不等待）。门铃只在引擎空闲时被接受，所以先等 idle。 */",
        "/* 等待循环里的看门狗：每 2 s 打一行状态，用来定位\"卡在哪一步\"。 */\n"
        "static void wd_line(const char* tag, uint32_t t0, uint32_t extra)\n"
        "{\n"
        "    rr_printf(\"[rr] STUCK in %s: %u ms  status=%x done=%x expect=%x extra=%x\\n\",\n"
        "              tag, (unsigned)((blit2_hal_tick() - t0) / 100000u),\n"
        "              (unsigned)blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS),\n"
        "              (unsigned)blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE),\n"
        "              (unsigned)g_done_expect, (unsigned)extra);\n"
        "}\n"
        "\n"
        "/* 带看门狗的 wait_idle（blit2.c 里的那个是共享的，不动它） */\n"
        "static void ring_wait_idle(void)\n"
        "{\n"
        "    uint32_t t0 = blit2_hal_tick(), next = t0;\n"
        "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS) & 1u) {\n"
        "        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line(\"submit_idle\", t0, 0); }\n"
        "    }\n"
        "}\n"
        "\n"
        "/* 敲门铃（不等待）。门铃只在引擎空闲时被接受，所以先等 idle。 */",
        'wd_line + ring_wait_idle', CR)
s = rep(s,
        "    blit2_hal_barrier();                      /* 描述符先落到 DDR */\n"
        "    blit2_wait_idle();                        /* 门铃需要 !busy */",
        "    blit2_hal_barrier();                      /* 描述符先落到 DDR */\n"
        "    ring_wait_idle();                         /* 门铃需要 !busy（带看门狗） */",
        'submit uses ring_wait_idle', CR)
save(p, s)

# ---------------- 主循环：UART 输入 + 心跳 ----------------
p = 'sim/frame_sim.c'
s, CR = load(p)
s = rep(s,
        "        if (tick >= 2) blit2_ring_wait(ring_done[tick & 1]);   /* 该环上一批必须先画完 */",
        "        /* UART 按键输入（WASD / hjkl / 方向键转义序列）：喂给自机的移动 */\n"
        "        {\n"
        "            static int kdx, kdy, kshoot = 1;\n"
        "            int ch, n;\n"
        "            for (n = 0; n < 16; n++) {\n"
        "                ch = rr_uart_getc();\n"
        "                if (ch < 0) break;\n"
        "                if (ch == 0x1b) { kdx = kdy = 0; continue; }   /* 方向键：按一次动一帧 */\n"
        "                if (ch == 'a' || ch == 'h' || ch == 'A' || ch == 'H') kdx = -1;\n"
        "                else if (ch == 'd' || ch == 'l' || ch == 'D' || ch == 'L') kdx = 1;\n"
        "                else if (ch == 'w' || ch == 'k' || ch == 'W' || ch == 'K') kdy = -1;\n"
        "                else if (ch == 's' || ch == 'j' || ch == 'S' || ch == 'J') kdy = 1;\n"
        "                else if (ch == ' ' || ch == 'z' || ch == 'Z') kshoot = !kshoot;\n"
        "                else if (ch == '.') { kdx = kdy = 0; }\n"
        "            }\n"
        "            player_set_input(kdx, kdy, kshoot);\n"
        "        }\n"
        "        if (tick >= 2) blit2_ring_wait(ring_done[tick & 1]);   /* 该环上一批必须先画完 */",
        'uart input in main loop', CR)
save(p, s)
print('patch2 done')
