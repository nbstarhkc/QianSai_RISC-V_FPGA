/* motion.h — 每逻辑步：积分 / 慢速消失 / 出界 / 碰撞调用 */
#ifndef ST_MOTION_H
#define ST_MOTION_H

#include "bullet_soa.h"
#include "collide.h"

void st_init_tables(void);

typedef struct StMotionStat {
    int32_t n_live;
    int32_t n_moved;
    int32_t n_killed;
    int32_t n_hit;
    int32_t n_oob;
    int32_t n_slow;
} StMotionStat;

/* nowait=0 时弹多会抬 interval（与原版一致）；返回存活弹数 */
int st_motion_step(BulletSoa* s, StShip* ship, int nowait, int process_slow_num,
                   int mode_ika_gw, StMotionStat* out);

#endif
