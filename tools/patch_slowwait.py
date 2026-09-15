# -*- coding: utf-8 -*-
"""修两处：
1) blit2_ring_wait 的超时：慢阶段（引擎 ~1 s/帧）里 CPU 合法地等 >2 s，不能当错误；
   改成"死等 + 记一次 slow 警告"，绝不能超时后复用引擎正在读的环。
2) 每次等完把引擎的 CYCLES 读出来（否则 est_cycles 是上一批的旧值）。
"""
import io

p = 'firmware/rr_board.c'
s = io.open(p, encoding='utf-8', newline='').read()
CRL = chr(13) + chr(10)
CR = CRL if CRL in s else '\n'

old = (
    "/* 等引擎把已提交的批次全部画完（下次写同一环、以及 present 前调用） */" + CR +
    "void blit2_ring_wait(uint32_t target)" + CR +
    "{" + CR +
    "    uint32_t t0 = blit2_hal_tick();" + CR +
    "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {" + CR +
    "        if ((uint32_t)(blit2_hal_tick() - t0) > 200000000u) { blit2.last_error = 0xdead; return; }" + CR +
    "    }" + CR +
    "    blit2.est_cycles = (uint64_t)blit2_hal_read(BLIT2_APB_BASE + BL2_CYCLES);" + CR +
    "    blit2.last_error = blit2_hal_read(BLIT2_APB_BASE + BL2_ERRCODE);" + CR +
    "}")

new = (
    "/* 等引擎把已提交的批次全部画完（下次写同一环、以及 present 前调用）。" + CR +
    " * 这里是**死等**：慢阶段（碎片爆发时引擎可能 ~1 s/帧）CPU 合法地等好几秒，不能当错误；" + CR +
    " * 超时后更不能返回去复用引擎正在读的环（会踩踏画面）。只记一次 slow 警告，供上层打印。 */" + CR +
    "uint32_t blit2_slow_ms;            /* 最近一次 ring_wait 的等待时长（ms），用于观察慢帧 */" + CR +
    "void blit2_ring_wait(uint32_t target)" + CR +
    "{" + CR +
    "    uint32_t t0 = blit2_hal_tick();" + CR +
    "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) { }" + CR +
    "    blit2_slow_ms = (uint32_t)((blit2_hal_tick() - t0) / 100000u);" + CR +
    "    blit2.est_cycles = (uint64_t)blit2_hal_read(BLIT2_APB_BASE + BL2_CYCLES);" + CR +
    "    blit2.last_error = blit2_hal_read(BLIT2_APB_BASE + BL2_ERRCODE);" + CR +
    "}")

assert s.count(old) == 1, s.count(old)
s = s.replace(old, new)

# submit 里也别把 last_error 遗留成 0xbad 之外的东西；保留 ring 溢出检查
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ring_wait 改成死等 + slow 观测')

# 主循环打印等待时长与周期数
p2 = 'sim/frame_sim.c'
s2 = io.open(p2, encoding='utf-8', newline='').read()
bs = chr(92)
old2 = ("            rr_printf(\"[rr] tick %d cmds %d cycles %u upd %u us build %u us sub %u us pres %u us" + bs + "n\"," + CR +
        "                      tick, d2_cmd_count(), (unsigned)blit2.est_cycles," + CR +
        "                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u)," + CR +
        "                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u));")
new2 = ("            rr_printf(\"[rr] tick %d cmds %d cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms" + bs + "n\"," + CR +
        "                      tick, d2_cmd_count(), (unsigned)blit2.est_cycles," + CR +
        "                      (unsigned)((ta - t0) / 100u), (unsigned)((t1 - ta) / 100u)," + CR +
        "                      (unsigned)((t2 - t1) / 100u), (unsigned)((t3 - t2) / 100u)," + CR +
        "                      (unsigned)blit2_slow_ms);")
assert s2.count(old2) == 1, ('old2', s2.count(old2))
s2 = s2.replace(old2, new2)
io.open(p2, 'w', encoding='utf-8', newline='').write(s2)
print('主循环打印 wait ms')
