# -*- coding: utf-8 -*-
"""给"逻辑步"分段计时：状态机 / 自机+激光+自机弹 / boss / 弹幕 VM(foe) / 碎片 / 背景。
密集弹幕到底卡在 CPU 还是引擎，先量出来再改。板端日志加一行 upd sec us。
"""
import io

BS = chr(92)
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
LF = '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', LF), new.replace('\n', LF)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep("""uint32_t g_sec[8];
static uint32_t g_sec_t;
#define SEC(i) do { uint32_t _t = blit2_hal_tick(); g_sec[i] += _t - g_sec_t; g_sec_t = _t; } while (0)""",
    """uint32_t g_sec[16];
static uint32_t g_sec_t;
#define SEC(i)  do { uint32_t _t = blit2_hal_tick(); g_sec[i]   += _t - g_sec_t; g_sec_t = _t; } while (0)
#define SECU(i) do { uint32_t _t = blit2_hal_tick(); g_sec[8+(i)] += _t - g_sec_t; g_sec_t = _t; } while (0)""",
    'g_sec[16] + SECU')

rep("""#define SEC(i) do { } while (0)""",
    """#define SEC(i) do { } while (0)
#define SECU(i) do { } while (0)""", 'PC 侧 SECU 空实现')

rep("""        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */
        switch (g_status) {""",
    """        /* ---- 壳的状态机（rr.c: move() 的 status 分支） ---- */
        SECU(5);
        switch (g_status) {""", 'SECU(5) 状态机前')

rep("""        /* 原版 move() 里每步都要跑的游戏更新 */
        if (g_status == ST_INGAME || g_status == ST_CLEAR) {
            player_move(1);
            player_move_lasers();
            moveShots();
        }
        moveBoss();
        foe_move_all(tick);
        frag_move();
        bg_move();
        }   /* 逻辑步循环结束（N 步 = 原版 frame 步） */""",
    """        /* 原版 move() 里每步都要跑的游戏更新（分段计时：SECU(5) 在上面状态机之前） */
        SECU(0);
        if (g_status == ST_INGAME || g_status == ST_CLEAR) {
            player_move(1);
            player_move_lasers();
            moveShots();
        }
        SECU(1);
        moveBoss();
        SECU(2);
        foe_move_all(tick);
        SECU(3);
        frag_move();
        SECU(4);
        bg_move();
        SECU(6);
        }   /* 逻辑步循环结束（N 步 = 原版 frame 步） */""", 'SECU 分段')

rep("""            { int k; for (k = 0; k < 8; k++) g_sec[k] = 0; }
            nwin = 0u;""",
    """            rr_printf("[rr]  upd sec us: ship %u boss %u foe %u frag %u bg %u menu %u  (每帧, N=%u步/帧)\\n",
                      (unsigned)(g_sec[8] / (100u * nwin)), (unsigned)(g_sec[9] / (100u * nwin)),
                      (unsigned)(g_sec[10] / (100u * nwin)), (unsigned)(g_sec[11] / (100u * nwin)),
                      (unsigned)(g_sec[12] / (100u * nwin)), (unsigned)(g_sec[13] / (100u * nwin)),
                      (unsigned)(g_sec[14] / (100u * nwin)));
            { int k; for (k = 0; k < 16; k++) g_sec[k] = 0; }
            nwin = 0u;""", 'upd 分节打印')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
