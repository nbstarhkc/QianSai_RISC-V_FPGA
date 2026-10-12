/* drawlist.h — 帧绘物流（s16.16，无 float 除、无每帧 get_deg） */
#ifndef ST_DRAWLIST_H
#define ST_DRAWLIST_H

#include "bullet_soa.h"

typedef struct DrawItem {
    s16p16_t sx, sy;     /* 屏幕中心 s16.16（诊断/整数路径） */
    int32_t  x, y;       /* 世界坐标 1/10000，提交时用与旧完全相同的 float 除 */
    float    size_f;     /* = Foe.bsize_f，d2_shape 的 size 参数 */
    int16_t  ang;        /* 0..1023 = 1023-get_deg(dx,dy) */
    float    scale;      /* size_f / nominal（旧 d2_shape 内部 sc） */
    u8       shape, color, kind;
    int32_t  cnt;
} DrawItem;

typedef struct DrawList {
    DrawItem items[ST_MAX_BODY];
    int32_t  n;
} DrawList;

/* 世界整数 → s16.16 屏幕。与旧 (float)x/10000 * D2_PX + 320 对齐策略见 .c 注释 */
s16p16_t st_w2sx16(int32_t x);
s16p16_t st_w2sy16(int32_t y);

/* 角度：仅在 (mx,my) 变化时调用 st_update_ang；draw 只读 ang */
int st_get_deg(int x, int y);
void st_update_ang(BulletSoa* s, int slot);

void st_drawlist_build(BulletSoa* s, DrawList* out, float nominal[ST_BULLET_TYPES]);

#endif
