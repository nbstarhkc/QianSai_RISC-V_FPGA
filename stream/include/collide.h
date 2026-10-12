/* collide.h — 自机碰撞（SoA 线性筛 + 扫掠，语义对齐 player_foe_hit） */
#ifndef ST_COLLIDE_H
#define ST_COLLIDE_H

#include "bullet_soa.h"

typedef struct StShip {
    int32_t x, y;
    int32_t invCnt;
    int32_t lives;
    int32_t gameOver;
    int32_t shipUsed;
} StShip;

/* 单弹命中（1=吃掉）。motion 内联用，与 st_collide_all 同几何。 */
int st_ship_hit(const BulletSoa* s, int slot, const StShip* ship);

/* 返回被吃掉的 slot 数；destroy 语义：invCnt>0 时不掉命（与原版同） */
int st_collide_all(BulletSoa* s, StShip* ship, int mode_ika_gw);

#endif
