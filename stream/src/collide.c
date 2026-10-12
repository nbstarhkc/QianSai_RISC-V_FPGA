/* collide.c — 与 player_foe_hit 同几何，但只扫 dense live */
#include "collide.h"

/* 与原版 foe.cc/ship.c 一致：扫掠线段到点距离平方 */
int st_ship_hit(const BulletSoa* s, int i, const StShip* ship)
{
    int64_t adx = (int64_t)s->x[i] - ship->x;
    int64_t ady = (int64_t)s->y[i] - ship->y;
    int64_t bmx, bmy, sx, sy, length, projection, distance;
    if (adx < 0) adx = -adx;
    if (ady < 0) ady = -ady;
    if (adx > ST_AABB || ady > ST_AABB) return 0;
    bmx = (s->x[i] - s->px[i]) >> 2;
    bmy = (s->y[i] - s->py[i]) >> 2;
    sx  = (ship->x - s->px[i]) >> 2;
    sy  = (ship->y - s->py[i]) >> 2;
    length = bmx * bmx + bmy * bmy;
    projection = bmx * sx + bmy * sy;
    distance = sx * sx + sy * sy;
    if (projection >= length) {
        sx -= bmx;
        sy -= bmy;
        distance = sx * sx + sy * sy;
    } else if (projection > 0) {
        distance -= projection * projection / length;
    }
    return distance < ST_HIT_W2;
}

int st_collide_all(BulletSoa* s, StShip* ship, int mode_ika_gw)
{
    int n = s->n_live, i, killed = 0;
    (void)mode_ika_gw; /* IKA/GW 吸收/反射：后续 Emitter 层接 shot 状态 */
    for (i = n - 1; i >= 0; i--) {
        int slot = s->live_idx[i];
        if (s->kind[slot] == 0) continue; /* battery 不参与自机碰撞 */
        if (!st_ship_hit(s, slot, ship)) continue;
        st_soa_kill(s, slot);
        killed++;
        if (ship->invCnt > 0) {
            /* 原版 destroyShip：无敌期直接 return，弹仍被吃掉 */
        } else {
            ship->shipUsed++;
            ship->lives--;
            if (ship->lives < 0) ship->gameOver = 1;
            else ship->invCnt = 240;
        }
    }
    return killed;
}
