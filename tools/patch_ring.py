# -*- coding: utf-8 -*-
"""给板端驱动加"双描述符环 + 异步提交"API（CPU 与引擎并行用）。"""
import io

p = 'firmware/rr_board.c'
s = io.open(p, encoding='utf-8', newline='').read()
CRL = chr(13) + chr(10)
CR = CRL if CRL in s else '\n'

old = (
    "void blit2_desc_write(int idx, const uint32_t d[20])" + CR +
    "{" + CR +
    "    uint32_t* p = (uint32_t*)(uintptr_t)(RR_DESC_BASE + (uint32_t)idx * 80u);" + CR +
    "    int i;" + CR +
    "    for (i = 0; i < 20; i++) p[i] = d[i];" + CR +
    "}")

new = (
    "/* ---------------- 双描述符环 + 异步提交（CPU 与引擎并行） ----------------" + CR +
    " * 一帧从『建命令 -> 等引擎画完』变成：" + CR +
    " *   建第 N 帧命令（此时引擎还在画第 N-1 帧）-> 等引擎空闲 -> 敲门铃 -> present 第 N-1 帧" + CR +
    " * 于是 CPU 的建命令时间被藏进引擎的执行时间里，不再空等。" + CR +
    " * RTL 前提（blit_dma_v2.v 已具备）：门铃时锁存 qf_base/qf_count；busy 期间允许" + CR +
    " * 改写 0x6c/0x70。两个环交替，写同一环前必须确认它的上一批（N-2 帧）已画完。 */" + CR +
    "#define RR_RING_SIZE  2048u          /* 每环 2048 条描述符（160 KB） */" + CR +
    "static uint32_t g_ring_base[2] = { RR_DESC_BASE, RR_DESC_BASE + RR_RING_SIZE * 80u };" + CR +
    "static int      g_ring_cur;" + CR +
    "static uint32_t g_done_expect;       /* 已提交批次的 desc_done 累计目标 */" + CR +
    "" + CR +
    "void blit2_ring_select(int ring)" + CR +
    "{" + CR +
    "    g_ring_cur = ring & 1;" + CR +
    "    blit2_hal_write(BLIT2_APB_BASE + BL2_DESC_BASE, g_ring_base[g_ring_cur]);" + CR +
    "}" + CR +
    "" + CR +
    "uint32_t blit2_ring_size(void) { return RR_RING_SIZE; }" + CR +
    "uint32_t blit2_ring_done(void) { return blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE); }" + CR +
    "uint32_t blit2_ring_expect(void) { return g_done_expect; }" + CR +
    "" + CR +
    "/* 等引擎把已提交的批次全部画完（下次写同一环、以及 present 前调用） */" + CR +
    "void blit2_ring_wait(uint32_t target)" + CR +
    "{" + CR +
    "    uint32_t t0 = blit2_hal_tick();" + CR +
    "    while (blit2_hal_read(BLIT2_APB_BASE + BL2_DESC_DONE) < target) {" + CR +
    "        if ((uint32_t)(blit2_hal_tick() - t0) > 200000000u) { blit2.last_error = 0xdead; return; }" + CR +
    "    }" + CR +
    "    blit2.est_cycles = (uint64_t)blit2_hal_read(BLIT2_APB_BASE + BL2_CYCLES);" + CR +
    "    blit2.last_error = blit2_hal_read(BLIT2_APB_BASE + BL2_ERRCODE);" + CR +
    "}" + CR +
    "" + CR +
    "/* 敲门铃（不等待）。门铃只在引擎空闲时被接受，所以先等 idle。 */" + CR +
    "void blit2_ring_submit(void)" + CR +
    "{" + CR +
    "    uint32_t n = blit2.desc_count;" + CR +
    "    if (n == 0u) return;" + CR +
    "    if (n > RR_RING_SIZE) { blit2.last_error = 0xbad; return; }" + CR +
    "    blit2_hal_barrier();                      /* 描述符先落到 DDR */" + CR +
    "    blit2_wait_idle();                        /* 门铃需要 !busy */" + CR +
    "    g_done_expect += n;" + CR +
    "    blit2_hal_write(BLIT2_APB_BASE + BL2_DESC_COUNT, n);" + CR +
    "    blit2_hal_write(BLIT2_APB_BASE + BL2_CONTROL, 4u);   /* bit2 queue_go */" + CR +
    "}" + CR +
    "" + CR +
    "void blit2_desc_write(int idx, const uint32_t d[20])" + CR +
    "{" + CR +
    "    uint32_t* p = (uint32_t*)(uintptr_t)(g_ring_base[g_ring_cur] + (uint32_t)idx * 80u);" + CR +
    "    int i;" + CR +
    "    for (i = 0; i < 20; i++) p[i] = d[i];" + CR +
    "}")

assert s.count(old) == 1, s.count(old)
s = s.replace(old, new)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ring API added to rr_board.c')
