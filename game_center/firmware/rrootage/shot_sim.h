/* shot_sim.h — shot.c 的移植（IKA/GW 模式的自机弹）。 */
#ifndef SHOT_SIM_H
#define SHOT_SIM_H

#include "foe_sim.h"

/* boss_sim.c 里的模式常量（同值重定义是合法的；这里给独立工具用） */
#ifndef NORMAL_MODE
#define NORMAL_MODE 0
#define PSY_MODE    1
#define IKA_MODE    2
#define GW_MODE     3
#endif

#define SHOT_MAX 64

typedef struct {
    int32_t xq, yq, mxq, myq;   /* 世界坐标/速度，s16.16 */
    int d;                      /* 朝向，1024 分度 */
    int cnt, color;
    int32_t hq;                 /* 高度，s16.16（宽度绘制不用） */
} Shot;

extern Shot shots[SHOT_MAX];
extern int score;
extern int shots_added;   /* 累计生成的弹数（自检/统计用） */

void initShots(void);
void addShot(int x, int y, int ox, int oy, int color);
void moveShots(void);
void drawShots(void);
void add_score(int s);

/* foe×自机 的 IKA 吸收 / GW 反射：返回 1 表示这颗弹被吃掉（调用方负责移除） */
int  shots_foe_hit(Foe* fe);

#endif
