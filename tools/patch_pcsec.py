# -*- coding: utf-8 -*-
"""PC 版 sim 也加 render_frame 分节计时（clock()），用来快速定位 build 段的大头。
板端不受影响（板端走原来的 CLINT 计时）。CRLF 感知。
"""
import io

CRL = chr(13) + chr(10)
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep("""#define SEC(i) do { } while (0)
#define SECU(i) do { } while (0)
#endif""",
    """#include <time.h>
static double g_sec_us[16];
static clock_t g_sec_clk;
#define SEC(i)  do { clock_t _c = clock(); g_sec_us[i]   += (double)(_c - g_sec_clk) * 1e6 / CLOCKS_PER_SEC; g_sec_clk = _c; } while (0)
#define SECU(i) do { clock_t _c = clock(); g_sec_us[8+(i)] += (double)(_c - g_sec_clk) * 1e6 / CLOCKS_PER_SEC; g_sec_clk = _c; } while (0)
#endif""", 'PC 版 SEC 计时')

rep("""#ifdef RR_BOARD
    g_sec_t = blit2_hal_tick();
#endif""",
    """#ifdef RR_BOARD
    g_sec_t = blit2_hal_tick();
#else
    g_sec_clk = clock();
#endif""", 'PC render_frame 基准')

# PC 主循环结束前打印分节（在汇总之前）
rep("""    printf("# ---- 汇总 ----""" + chr(92) + """n");""",
    """    printf("# build 分节 us/帧: bg %.0f boss %.0f laser %.0f frag %.0f ship %.0f bullet %.0f hud %.0f" """ + chr(92) + """n",
           g_sec_us[0] / frames, g_sec_us[1] / frames, g_sec_us[2] / frames,
           g_sec_us[3] / frames, g_sec_us[4] / frames, g_sec_us[5] / frames,
           g_sec_us[6] / frames);
    printf("# ---- 汇总 ----""" + chr(92) + """n");""", 'PC 打印分节')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
