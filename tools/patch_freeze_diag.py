#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""给游戏 app 加"能定位卡死"的诊断（都只动移植层，不动游戏逻辑）：
  1. 日志改阻塞式：异步环在等循环里没人抽干时会把 STUCK/统计行丢掉 -> 卡死变成全静默。
  2. 切模式/起演示那条路上打分段标记，C 代码里自旋能定位到具体调用。
  3. 引擎等待（ring_wait）加 3 s 上限：超时丢弃这一批并打诊断，把冻死降级成跳帧。
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def patch(rel, pairs):
    p = os.path.join(ROOT, rel)
    raw = open(p, 'rb').read()
    crlf = b'\r\n' in raw
    t = raw.decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        n = t.count(old)
        if n != 1:
            raise SystemExit('!! %s: expect 1 match, got %d:\n%s' % (rel, n, old[:120]))
        t = t.replace(old, new)
    open(p, 'wb').write(t.replace('\n', '\r\n').encode('utf-8') if crlf else t.encode('utf-8'))
    print('patched', rel)


# 1) 阻塞式日志
patch('sim/frame_sim.c', [(
    '    rr_log_set_async(1);',
    '    /* 诊断构建：阻塞式日志（异步环在等循环里没人抽干 -> STUCK/统计行会丢，\n'
    '     * 卡死就变全静默）。1 行/32 帧的阻塞开销可忽略。 */\n'
    '    rr_log_set_async(0);',
)])

# 2) 切模式/起演示 分段标记
patch('sim/frame_sim.c', [(
    """    mode = g_slcMode;
    foe_init(); frag_init(); initShots();
    player_init(mode);
    init_stage_state(s_);
    createBoss(stageSeed, stageRank, s_ / SAME_RANK_STAGE_NUM);
    g_demoStg = s_;""",
    """    mode = g_slcMode;
    rr_printf("[rr] demo: mode %d stage %d foe_init\\n", g_slcMode, s_);
    foe_init(); frag_init(); initShots();
    rr_printf("[rr] demo: player_init\\n");
    player_init(mode);
    rr_printf("[rr] demo: init_stage_state\\n");
    init_stage_state(s_);
    rr_printf("[rr] demo: createBoss\\n");
    createBoss(stageSeed, stageRank, s_ / SAME_RANK_STAGE_NUM);
    rr_printf("[rr] demo: done\\n");
    g_demoStg = s_;""",
)])

# 3) 引擎等待 3 s 上限 + 诊断
patch('firmware/rr_board.c', [(
    """    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {
        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line("ring_wait", t0, target); }
    }""",
    """    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {
        if ((uint32_t)(blit2_hal_tick() - next) > 200000000u) { next = blit2_hal_tick(); wd_line("ring_wait", t0, target); }
        /* 3 s 还等不到就把这一批当丢弃：宁可少一帧，也不能让 CPU 永远卡在这里。
         * 引擎真卡住的话后面每批都会走到这里，日志会连续报出来。 */
        if ((uint32_t)(blit2_hal_tick() - t0) > 300000000u) {
            wd_line("ring_wait_giveup", t0, target);
            g_done_expect = blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE);
            break;
        }
    }""",
)])

print('OK')
