/* foe_soa.h — Foe 热字段 ↔ BulletSoa 同步桥
 *
 * BML/冷态仍挂在 Foe（game_center 侧，不改）。热循环（move/collide/draw）
 * 走 dense SoA。spawn/kill/BML 后调用 sync；draw 只读 SoA。
 * 字段值与顺序语义与旧 Foe 逐位一致（见 test_foe_parity）。
 */
#ifndef STREAM_FOE_SOA_H
#define STREAM_FOE_SOA_H

#include "bullet_soa.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Foe 热字段镜像（与 foe_sim.h Foe 前缀字段一一对应，不拉 BML 头） */
typedef struct FoeHot {
    int spc;
    int x, y, px, py;
    int vx, vy, mx, my;
    int d, spd;
    int xRev;            /* 与 Foe.xReverse 同语义（+1/-1） */
    int cnt, cntTotal, slowMvCnt;
    fix_t speedRank;
    int color, shapeType;
    int bshape;
    fix_t bsize;
    float bsize_f;
} FoeHot;

void st_foe_soa_reset(BulletSoa* s);
/* 单槽：Foe → SoA（spawn/import）；slot 为池下标 */
void st_foe_import(BulletSoa* s, int slot, const FoeHot* h);
/* 单槽：SoA → Foe（move 后回写） */
void st_foe_export(const BulletSoa* s, int slot, FoeHot* h);
/* 全池扫描 import（live_flag[i] 非 0 且 spc!=BATTERY 才进 SoA 弹体；
 * BATTERY 留在 Foe 侧不进 dense 弹体表） */
int  st_foe_import_live(BulletSoa* s, const FoeHot* pool, const uint8_t* live_flag, int n);
/* 导出全部 live 回 pool（按 slot） */
void st_foe_export_live(const BulletSoa* s, FoeHot* pool, int n);

#ifdef __cplusplus
}
#endif
#endif
