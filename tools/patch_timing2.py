# -*- coding: utf-8 -*-
"""修我上一补丁留下的两个问题：
1) tick 没初始化（原版是 int tick = 0）→ 起始值是栈垃圾，实测从 510559 起跳。
2) tps/分节统计：窗口在慢帧路径上被每帧清零，但除数写死 32 帧 → 数字失真；
   改成按窗口内真实帧数 nwin 除，tps 用 64 位算避免溢出。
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


rep("""    uint32_t tps_tick0 = 0u, tps_us0 = prv_us;   /* 逻辑步率统计窗口 */
    int frame, nstep;""",
    """    uint32_t tps_tick0 = 0u, tps_us0 = prv_us;   /* 逻辑步率统计窗口 */
    uint32_t nwin = 0u;                          /* 窗口内已累计的渲染帧数 */
    int frame, nstep;""", 'nwin 声明')

rep("""            uint32_t frame_us = (t3 - t0) / 100u;
            uint32_t rate = (uint32_t)blit2_hal_tick() / 100u - tps_us0;
            unsigned tps = rate ? (unsigned)(((uint32_t)(tick - tps_tick0) * 1000000u) / rate) : 0u;
            tps_tick0 = (uint32_t)tick; tps_us0 = (uint32_t)blit2_hal_tick() / 100u;
        if ((frame & 31) == 0 || frame_us > 100000u) {""",
    """            uint32_t frame_us = (t3 - t0) / 100u;
            nwin++;
        if ((frame & 31) == 0 || frame_us > 100000u) {
            uint32_t now_us2 = (uint32_t)blit2_hal_tick() / 100u;
            uint32_t rate = now_us2 - tps_us0;
            unsigned tps = rate ? (unsigned)(((uint64_t)(uint32_t)(tick - tps_tick0) * 1000000u) / rate) : 0u;
            tps_tick0 = (uint32_t)tick; tps_us0 = now_us2;""", 'tps 计算移到打印分支')

rep("""            rr_printf("[rr]  calls/frame: emit_cell %u d2_square %u line %u box %u QD %u\\n",
                      (unsigned)(g_n_ec / 32u), (unsigned)(g_n_sq / 32u),
                      (unsigned)(g_n_line / 32u), (unsigned)(g_n_box / 32u),
                      (unsigned)(g_n_qd / 32u));
            g_n_ec = g_n_sq = g_n_line = g_n_box = 0; g_n_qd = 0;
            rr_printf("[rr]  sec us: bg %u boss %u laser %u frag %u ship %u bullet %u hud %u\\n",
                      (unsigned)(g_sec[0] / 3200u), (unsigned)(g_sec[1] / 3200u),
                      (unsigned)(g_sec[2] / 3200u), (unsigned)(g_sec[3] / 3200u),
                      (unsigned)(g_sec[4] / 3200u), (unsigned)(g_sec[5] / 3200u),
                      (unsigned)(g_sec[6] / 3200u));
            { int k; for (k = 0; k < 8; k++) g_sec[k] = 0; }""",
    """            rr_printf("[rr]  N=%u calls/frame: emit_cell %u d2_square %u line %u box %u QD %u\\n",
                      (unsigned)nwin,
                      (unsigned)(g_n_ec / nwin), (unsigned)(g_n_sq / nwin),
                      (unsigned)(g_n_line / nwin), (unsigned)(g_n_box / nwin),
                      (unsigned)(g_n_qd / nwin));
            g_n_ec = g_n_sq = g_n_line = g_n_box = 0; g_n_qd = 0;
            rr_printf("[rr]  sec us: bg %u boss %u laser %u frag %u ship %u bullet %u hud %u\\n",
                      (unsigned)(g_sec[0] / (100u * nwin)), (unsigned)(g_sec[1] / (100u * nwin)),
                      (unsigned)(g_sec[2] / (100u * nwin)), (unsigned)(g_sec[3] / (100u * nwin)),
                      (unsigned)(g_sec[4] / (100u * nwin)), (unsigned)(g_sec[5] / (100u * nwin)),
                      (unsigned)(g_sec[6] / (100u * nwin)));
            { int k; for (k = 0; k < 8; k++) g_sec[k] = 0; }
            nwin = 0u;""", '分节统计按真实帧数')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('已修 tick 初始化 + tps/分节统计')
