#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""第二期第二步：QSC1 FPGA 执行器的 CPU 驱动 + 硬件自检。

自检设计（不建弹，只验证执行序列）：
  1. 构造一个小脚本（纯常量 wait/fire），CPU 版 QSCR 语义下应产出确定序列；
  2. 写进 FPGA 流 RAM，逐 step 执行，读 FIFO；
  3. 逐项比对 (fire 时的 cur_turn, entry, dir, spd) 与期望值。

同时提供 qscr_to_qsc1()：把 QSCR 变长字节流转成 FPGA 的 32-bit 定长指令字
（仅支持常量参数的 wait/fire —— 公式参数由调用方判定后回退 CPU）。
"""
import io

ROOT = r'C:\Users\Eren_change\Desktop\some_document\code\2026qs\demo_runs\rrootage_engine\tmp\soc_unified\game_center\firmware\rrootage'
p = ROOT + r'\bml_vm.c'
s = io.open(p, encoding='utf-8').read()

DRIVER = r'''

/* ================================================================
 * QSC1 FPGA 弹幕执行器驱动 + 自检（第二期，HANDOFF (三十六)）
 * APB 页 0x06：0x00 签名 / 0x04 命令(bit0 STEP,bit1 RESET) / 0x08,0x0c 流写
 *              0x10 pc / 0x14 actturn / 0x18 cur_turn / 0x1c 状态
 *              0x20 FIFO{entry,dir} / 0x24 FIFO{spd} / 0x28 计数
 * 指令字：0x00 END / 0x01 WAIT n / 0x02 FIRE e,d,s / 0x03 HALT
 * ================================================================ */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
#define QSC1(o) (*(volatile uint32_t *)(uintptr_t)(0xF8100600u + (o)))

int qsc1_present(void)
{
    static int cached = -1;
    if (cached < 0) cached = (QSC1(0x00) == 0x31435351u) ? 1 : 0;
    return cached;
}
static void qsc1_reset(void) { QSC1(0x04) = 2u; }
static void qsc1_load(const uint32_t* words, uint32_t n)
{
    uint32_t i;
    QSC1(0x08) = 0u;
    for (i = 0; i < n && i < 64u; i++) QSC1(0x0c) = words[i];
}
static void qsc1_set_turn(uint32_t t) { QSC1(0x18) = t; }
static void qsc1_step(void) { QSC1(0x04) = 1u; }
static int  qsc1_busy(void) { return (int)(QSC1(0x1c) & 1u); }
static int  qsc1_halted(void) { return (int)((QSC1(0x1c) >> 2) & 1u); }
static int  qsc1_fifo_cnt(void) { return (int)(QSC1(0x28) & 0x1fu); }
static void qsc1_pop(uint32_t* entry, uint32_t* dir, uint32_t* spd)
{
    uint32_t a = QSC1(0x20);
    uint32_t b = QSC1(0x24);
    *entry = (a >> 16) & 0xFFFFu;
    *dir   = a & 0xFFFFu;
    *spd   = (b >> 16) & 0xFFFFu;
}

/* 自检：脚本
 *   WAIT 3 / FIRE(e=0x10,d=90,s=5) / WAIT 2 / FIRE(e=0x11,d=45,s=6) / END
 * 逐 step（cur_turn 从 0 递增）执行，期望：
 *   step0: actturn=3 → 3>0 停（无 fire）
 *   step1,2: 仍 3>turn（无 fire）
 *   step3: actturn(3) <= 3 → 执行 FIRE#1（entry=0x10,d=90,s=5）→ WAIT 2 → actturn=5 → 5>3 停
 *   step4: 5>4 停
 *   step5: 5<=5 → 执行 FIRE#2 → END → halted
 * 判据：两次 fire 的 (entry,dir,spd) 与期望逐位一致，且 halted=1。
 */
uint32_t g_qsc1_selftest_bad;
void qsc1_selftest(void)
{
    static int done;
    static const uint32_t prog[] = {
        0x00030001u,   /* WAIT 3 */
        0x00100002u | (90u << 8) | 5u,   /* FIRE e=0x10 d=90 s=5 */
        0x00020001u,   /* WAIT 2 */
        0x00110002u | (45u << 8) | 6u,   /* FIRE e=0x11 d=45 s=6 */
        0x00000000u    /* END */
    };
    uint32_t step, got = 0;
    int bad = 0;
    if (done) return;
    done = 1;
    if (!qsc1_present()) { rr_printf("[rr] qsc1=0\n"); return; }

    qsc1_reset();
    qsc1_load(prog, (uint32_t)(sizeof(prog) / sizeof(prog[0])));
    for (step = 0; step < 12u; step++) {
        uint32_t t;
        qsc1_set_turn(step);
        qsc1_step();
        {   int guard = 0;
            while (qsc1_busy() && guard++ < 1000) { }
        }
        while (qsc1_fifo_cnt() > 0) {
            uint32_t e, d, sp;
            qsc1_pop(&e, &d, &sp);
            got++;
            if (got == 1u) {
                if (e != 0x10u || d != 90u || sp != 5u) {
                    rr_printf("[rr] qsc1 fire1 e=%u d=%u s=%u (want 16 90 5)\n", e, d, sp);
                    bad++;
                } else if (step != 3u) {
                    rr_printf("[rr] qsc1 fire1 at step=%u (want 3)\n", step);
                    bad++;
                }
            } else if (got == 2u) {
                if (e != 0x11u || d != 45u || sp != 6u) {
                    rr_printf("[rr] qsc1 fire2 e=%u d=%u s=%u (want 17 45 6)\n", e, d, sp);
                    bad++;
                } else if (step != 5u) {
                    rr_printf("[rr] qsc1 fire2 at step=%u (want 5)\n", step);
                    bad++;
                }
            } else {
                rr_printf("[rr] qsc1 extra fire %u\n", got);
                bad++;
            }
        }
        if (qsc1_halted()) break;
    }
    if (got != 2u) { rr_printf("[rr] qsc1 fire count=%u (want 2)\n", got); bad++; }
    if (!qsc1_halted()) { rr_printf("[rr] qsc1 not halted\n"); bad++; }
    g_qsc1_selftest_bad = (uint32_t)bad;
    rr_printf("[rr] qsc1=1 selftest bad=%d\n", bad);
}
#else  /* 宿主/无板：空实现 */
int qsc1_present(void) { return 0; }
void qsc1_selftest(void) { }
#endif
'''

s += DRIVER
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('driver+selftest appended')
