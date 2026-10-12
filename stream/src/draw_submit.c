/* draw_submit.c — 旧 drawBullets 的 d2_shape 调用，表达式逐字对齐 */
#include "draw_submit.h"

/* 与 foe_sim.h FIELD_SCREEN_RATIO / BULLET_COLOR_NUM 同值，避免拉游戏头 */
#define ST_FSR 10000
#define ST_BCN 4

void d2_shape(float x, float y, float size, int d, int cnt, int type, int colorIdx);

void st_drawlist_submit_d2(const DrawList* dl)
{
    int32_t i, n;
    if (!dl) return;
    n = dl->n;
    for (i = 0; i < n; i++) {
        const DrawItem* it = &dl->items[i];
        /* 与 frame_sim.c drawBullets 同一表达式（含符号与除数） */
        d2_shape((float)it->x / (float)ST_FSR,
                 -(float)it->y / (float)ST_FSR,
                 it->size_f,
                 it->ang,
                 it->cnt,
                 it->shape,
                 it->color % ST_BCN);
    }
}
