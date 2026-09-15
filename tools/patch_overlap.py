# -*- coding: utf-8 -*-
"""板端主循环改成 CPU/引擎并行：建第 N 帧命令时引擎仍在画第 N-1 帧。"""
import io

p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CRL = chr(13) + chr(10)
CR = CRL if CRL in s else '\n'
bs = chr(92)

# 1) 替换循环前半段（选环 + 更新 + 建命令）
old1 = (
    "    for (tick = 0;; tick++) {" + CR +
    "        /* CLINT 计时：upd = 游戏更新（弹幕 VM/boss/foe/自机/碎片）" + CR +
    "         *            build = 命令生成（draw2 + 软浮点三角函数）" + CR +
    "         *            eng   = 引擎执行这一批描述符" + CR +
    "         *            (wait 只 ~0.5 ms：scanout 的帧计数比 60 Hz 快，没有限帧) */" + CR +
    "        uint32_t t0 = blit2_hal_tick(), ta, t1, t2, t3;" + CR +
    "        player_move(1);" + CR +
    "        moveBoss();" + CR +
    "        player_move_lasers();" + CR +
    "        moveShots();" + CR +
    "        foe_move_all(tick);" + CR +
    "        frag_move();" + CR +
    "        bg_move();" + CR +
    "        ta = blit2_hal_tick();" + CR +
    "" + CR +
    "        render_frame();" + CR +
    "        t1 = blit2_hal_tick();" + CR +
    "        if (tick < 2) rr_printf(\"[rr] frame %d cmds %d" + bs + "n\", tick, d2_cmd_count());" + CR +
    "        if (d2_end_frame() < 0) {" + CR +
    "            if ((tick & 31) == 0)" + CR +
    "                rr_printf(\"[rr] engine error %u at tick %d (cmds %d)" + bs + "n\"," + CR +
    "                          blit2.last_error, tick, d2_cmd_count());" + CR +
    "            blit2_wait_idle();" + CR +
    "        }" + CR +
    "        t2 = blit2_hal_tick();" + CR +
    "        blit2_present(blit2_fb(g_back_fb));" + CR +
    "        blit2_wait_vsync();" + CR +
    "        t3 = blit2_hal_tick();" + CR +
    "        g_back_fb ^= 1;")

new1 = (
    "    /* CPU/引擎并行：双描述符环交替。第 N 帧的命令在引擎还在画第 N-1 帧时就建好，" + CR +
    "     * 敲门铃只需要等引擎空闲（门铃必须 !busy），present 的是上一帧（它已经画完）。" + CR +
    "     * 于是 CPU 的建命令时间被藏进引擎的执行时间里。 */" + CR +
    "    uint32_t ring_done[2] = { 0u, 0u };   /* 每个环上一批画完后的 desc_done 目标 */" + CR +
    "    for (tick = 0;; tick++) {" + CR +
    "        /* 计时分段：upd 游戏更新 / build 命令生成 / sub 等引擎空闲+敲门铃 / pres present+vsync */" + CR +
    "        uint32_t t0 = blit2_hal_tick(), ta, t1, t2, t3;" + CR +
    "        if (tick >= 2) blit2_ring_wait(ring_done[tick & 1]);   /* 该环上一批必须先画完 */" + CR +
    "        blit2_ring_select(tick & 1);" + CR +
    "        player_move(1);" + CR +
    "        moveBoss();" + CR +
    "        player_move_lasers();" + CR +
    "        moveShots();" + CR +
    "        foe_move_all(tick);" + CR +
    "        frag_move();" + CR +
    "        bg_move();" + CR +
    "        ta = blit2_hal_tick();" + CR +
    "" + CR +
    "        render_frame();" + CR +
    "        t1 = blit2_hal_tick();" + CR +
    "        if (tick < 2) rr_printf(\"[rr] frame %d cmds %d" + bs + "n\", tick, d2_cmd_count());" + CR +
    "        blit2_ring_submit();               /* 等 idle 后敲门铃，不等画完 */" + CR +
    "        ring_done[tick & 1] = blit2_ring_expect();" + CR +
    "        if (blit2.last_error) {" + CR +
    "            if ((tick & 31) == 0)" + CR +
    "                rr_printf(\"[rr] engine error %u at tick %d (cmds %d)" + bs + "n\"," + CR +
    "                          blit2.last_error, tick, d2_cmd_count());" + CR +
    "        }" + CR +
    "        t2 = blit2_hal_tick();" + CR +
    "        if (tick > 0) blit2_present(blit2_fb(g_back_fb ^ 1));   /* 上一帧已画完 */" + CR +
    "        blit2_wait_vsync();" + CR +
    "        t3 = blit2_hal_tick();" + CR +
    "        g_back_fb ^= 1;")
assert s.count(old1) == 1, ('old1', s.count(old1))
s = s.replace(old1, new1)

# 2) 打印分段名字
old2 = ("            rr_printf(\"[rr] tick %d cmds %d cycles %u upd %u us build %u us eng %u us wait %u us" + bs + "n\"," + CR +
        "                      tick, d2_cmd_count(), (unsigned)blit2.est_cycles," + CR +
        "                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u)," + CR +
        "                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u));")
new2 = ("            rr_printf(\"[rr] tick %d cmds %d cycles %u upd %u us build %u us sub %u us pres %u us" + bs + "n\"," + CR +
        "                      tick, d2_cmd_count(), (unsigned)blit2.est_cycles," + CR +
        "                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u)," + CR +
        "                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u));")
assert s.count(old2) == 1, ('old2', s.count(old2))
s = s.replace(old2, new2)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('board main loop now overlaps CPU and engine')
