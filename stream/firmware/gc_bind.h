/* game_center 接入说明（stream 树）
 *
 * 全部优化在 stream/，玩法/效果不变。接入游戏中心时：
 *
 * 1. 硬件：ddr3_example_top 里 blit_queue 的 W 口接到 axi_bridge_w2
 *    （e_wdata[63:0], e_wstrb[7:0]）；blit_dma 用 pixel_pair 出双像素。
 *    旧 32-bit 驱动保持 e_wstrb[7:4]=0 即可，像素结果不变。
 *
 * 2. rRootage：foe 弹体迁到 stream SoA（include/bullet_soa.h），绘制走
 *    DrawList → 现有仿射提交。BML 仍可暂时挂在 Emitter 侧逐步收编。
 *
 * 3. Kit / 雷霆 / 地牢 / 量子：共用 hw.c 提交路径自动受益于双像素写；
 *    实体数组可按 SoA 原则热字段前置（已部分做过 Foe），值与顺序不变。
 *
 * 4. 验收：五款玩法与特效目视/操作与旧版一致；rr_bench / test_rrootage
 *    desc_hash 在迁完 SoA 前保持 81b3d2084fa82a52；引擎 p07 写节拍下降。
 */
#ifndef STREAM_GC_H
#define STREAM_GC_H
/* 适配层符号由 firmware/ 侧实现；本头只定契约。 */
void stream_gc_bind(void);
#endif
