# -*- coding: utf-8 -*-
"""给板端 app 加"截图"：UART 收到 'P' -> 冻结画面 -> 把当前显示的 framebuffer
原样（640x480x4 ARGB8888，不压缩不缩放）从串口吐出来。"""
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


# 1) rr_board.c: 公开 UART 原始写（截图用，比 rr_printf 快得多）
p = 'firmware/rr_board.c'
s, CR = load(p)
s = rep(s, "int rr_uart_getc(void)",
        "/* 原始字节流写出（截图用）。115200 波特下 1.2 MB 约 107 s。 */" + CR +
        "void rr_uart_write(const uint8_t* p, uint32_t n)" + CR +
        "{" + CR +
        "    uint32_t i;" + CR +
        "    for (i = 0; i < n; i++) uart_putc((char)p[i]);" + CR +
        "}" + CR +
        "" + CR +
        "int rr_uart_getc(void)",
        'rr_uart_write', CR)
save(p, s)
p = 'firmware/rr_board.h'
s, CR = load(p)
s = rep(s, "int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */",
        "int rr_uart_getc(void);          /* 非阻塞读串口一个字节，-1 = 无数据（按键输入用） */" + CR +
        "void rr_uart_write(const uint8_t* p, uint32_t n);   /* 原样写字节流（截图） */",
        'rr_uart_write decl', CR)
save(p, s)

# 2) frame_sim.c: 'P' 触发 + 冻结 + dump
p = 'sim/frame_sim.c'
s, CR = load(p)
s = rep(s, "                else if (ch == '.' ) { kdx = kdy = 0; }",
        "                else if (ch == '.' ) { kdx = kdy = 0; }" + CR +
        "                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */",
        'P key (1)', CR)
s = rep(s, "                else if (ch == '.' ) { kdx = kdy = 0; }" + CR +
           "                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */" + CR +
           "                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;",
        "                else if (ch == '.' ) { kdx = kdy = 0; }" + CR +
        "                else if (ch == 'p' || ch == 'P') g_shot_req = 1;   /* 截图 */" + CR +
        "                else if (ch == 13 || ch == 10 || ch == 'q' || ch == 'Q') kbtn = 1;",
        'P key (order ok)', CR)
# 冻结：提交/更新时若在截图就跳过（保持 framebuffer 内容不变）
s = rep(s, "        /* 原版 move()：TITLE 只跑 boss/foes/background；GAMEOVER 再加 frags；其余全跑 */",
        "        if (g_shot_req) {                 /* 截图：冻住画面（不更新、不画、不翻页） */" + CR +
        "            const uint8_t* fb;" + CR +
        "            uint32_t hdr[3];" + CR +
        "            rr_uart_write((const uint8_t*)\"SHOTRAW1\", 8);" + CR +
        "            hdr[0] = (uint32_t)FB_W; hdr[1] = (uint32_t)FB_H; hdr[2] = 0xFFFFFFFFu;" + CR +
        "            rr_uart_write((const uint8_t*)hdr, 12);" + CR +
        "            fb = (const uint8_t*)(uintptr_t)blit2_fb(g_disp_fb);" + CR +
        "            rr_uart_write(fb, (uint32_t)FB_W * (uint32_t)FB_H * 4u);" + CR +
        "            rr_uart_write((const uint8_t*)\"SHOTEND1\", 8);" + CR +
        "            rr_printf(\"[rr] shot sent (%ux%u)\\n\", (unsigned)FB_W, (unsigned)FB_H);" + CR +
        "            g_shot_req = 0;" + CR +
        "            continue;                     /* 本帧什么都不做，画面保持原样 */" + CR +
        "        }" + CR +
        "        /* 原版 move()：TITLE 只跑 boss/foes/background；GAMEOVER 再加 frags；其余全跑 */",
        'shot dump', CR)
# g_shot_req / g_disp_fb 定义
s = rep(s, "int g_in_dx, g_in_dy, g_in_btn;     /* UART 输入状态（板端主循环每帧更新） */",
        "int g_in_dx, g_in_dy, g_in_btn;     /* UART 输入状态（板端主循环每帧更新） */" + CR +
        "static int g_shot_req = 0;          /* 'P' 触发：原样 dump 当前显示帧 */" + CR +
        "static int g_disp_fb = 0;           /* 正在显示的 framebuffer（present 的那个） */",
        'shot globals', CR)
# present 时记录当前显示的是哪一块
s = rep(s, "        if (tick > 0) blit2_present(blit2_fb(g_back_fb ^ 1));   /* 上一帧已画完 */",
        "        if (tick > 0) { blit2_present(blit2_fb(g_back_fb ^ 1)); g_disp_fb = g_back_fb ^ 1; }" + CR +
        "        else { g_disp_fb = g_back_fb; }",
        'track displayed fb', CR)
save(p, s)
print('截图功能已加')
