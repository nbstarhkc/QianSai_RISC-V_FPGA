/* rr_bench.h — 固定弹幕压测场景（大 boss 弹幕风暴的可复现替身）。
 *
 * 目的：用同一场战斗当 A/B 尺子。玩法回归仍以 test_rrootage 的 desc_hash
 * 为准；这里只负责「负载可复现」——固定 seed、固定电池/弹幕、自机钉住位置。
 *
 * 游戏逻辑一行不改：
 *   - 弹幕照常 foe_move_all 移动/出界/慢速消失
 *   - 碰撞照常 player_foe_hit 扫掠判定（命中仍吃掉子弹）
 *   - 无敌只钉 ship.invCnt，与原版无敌帧同路径（player_destroy 内 return）
 *
 * 键位：'y' 进入 / 再按打出 RRBN 并退出（避开 gc_poll 的 a d w s f j k x space q p %）。
 */
#ifndef RR_BENCH_H
#define RR_BENCH_H

#include <stdint.h>

void rr_bench_start(void);     /* 清场并生成固定风暴；置 rr_bench_on */
int  rr_bench_active(void);
void rr_bench_stop(void);
/* 每逻辑步一次：记录 nf（存活弹）与 foe 段 ticks；n_cmd 为本步 bml_impl_run 次数 */
/* step_idx is the logic step's position within the display frame: the bml spike
   is only attributable to a cold D-cache if it lives at index 0. */
void rr_bench_step(uint32_t foe_ticks, int nf, int n_impl, unsigned step_idx);
/* 固定逻辑步数（默认 600）。到数自动 report；再按 'y' 也可。 */
#define RR_BENCH_STEPS 600
void rr_bench_report(void);    /* 打 RRBN 最差 3 帧均值 + 分位 */
uint64_t rr_bench_hash(void);  /* 本场景累计 FNV（宿主/板端对比用） */

#endif
