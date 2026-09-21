/* frag_sim.h — 碎片系统（frag.c 的定点移植）。
 *
 * 原版 Frag 用 float 存世界单位；这里用 Q16.48（与 VM 同一精度约定），
 * 渲染时再转屏幕坐标。
 */
#ifndef FRAG_SIM_H
#define FRAG_SIM_H

#include "foe_sim.h"

#define FRAG_MAX 512
#define FRAG_COLOR_NUM 2

typedef struct {
    fix_t x, y, z;
    fix_t mx, my, mz;
    fix_t width;
    int d1, d2, md1, md2;
    int r[FRAG_COLOR_NUM], g[FRAG_COLOR_NUM], b[FRAG_COLOR_NUM];
    int cp;                 /* fragColors 的组下标（frag.c 的 cp），渲染取色用 */
    int cnt;
} Frag;

void frag_init(void);
void frag_move(void);
int  frag_alive(void);
int  frag_next(int first); /* first active slot >= first, FRAG_MAX if none */
const Frag* frag_pool(void);

/* frag.c 的接口（boss/子弹/自机/激光 用） */
void frag_add_boss(fix_t x, fix_t y, fix_t z, fix_t width, int d);
void frag_add_shape(fix_t x, fix_t y, fix_t size, int d, int cnt, int type, int mx, int my);
void frag_add_ship(fix_t x, fix_t y);
void frag_add_laser(int x, int y, int width);

#endif /* FRAG_SIM_H */
