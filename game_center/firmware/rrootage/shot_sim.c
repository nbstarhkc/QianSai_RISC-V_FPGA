/* shot_sim.c — shot.c 的移植（IKA/GW 模式的自机弹）。
 *
 * 逐行照抄 addShot/moveShots/drawShots；绘制从 GL_LINES+QUAD 换成图集的
 * shot_c0..c2 精灵（d2_shot）。触发点（原版在 ship.c 与 foe.cc 里）：
 *   IKA：吸收同色弹 -> ship.absEng++ -> 自机每 ABSENG_CNT 发一颗跟踪弹，命中扣 64
 *   GW ：反射范围内的弹 -> addShot(color=2)，命中扣 30
 * 这两个触发点通过 foe_sim.c 的回调 g_foe_ship_hit 接进来（独立工具里为 NULL）。
 */
#include "shot_sim.h"
#include "player_sim.h"
#include "draw2_sim.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

Shot shots[SHOT_MAX];
static int shotIdx = SHOT_MAX;
int score = 0;
int shots_added = 0;

extern int mode;                 /* boss_sim.c */
void boss_damage(int dmg);       /* boss_sim.c */
int  boss_get_x(void);           /* boss_sim.c */
int  boss_get_y(void);           /* boss_sim.c */
int  get_distance(int x, int y); /* boss_sim.c（degutil.c 的 getDistance） */

#define SHOT_SPEED 4096
#define SHOT_HEIHGT_SPEED ((float)SHOT_SPEED/FIELD_SCREEN_RATIO)

void initShots(void)
{
    int i;
    for (i = 0; i < SHOT_MAX; i++) shots[i].cnt = -1;
}

void add_score(int s) { score += s; }

/* shot.c: addShot —— 在自机位置生成一颗朝 (ox,oy) 方向、cnt 帧后命中的弹 */
void addShot(int x, int y, int ox, int oy, int color)
{
    int i, d, ds;
    Shot* st;
    for (i = 0; i < SHOT_MAX; i++) {
        shotIdx--; if (shotIdx < 0) shotIdx = SHOT_MAX - 1;
        if (shots[shotIdx].cnt < 0) break;
    }
    if (i >= SHOT_MAX) return;
    shots_added++;
    st = &shots[shotIdx];
    st->x = (float)x / FIELD_SCREEN_RATIO;
    st->y = -(float)y / FIELD_SCREEN_RATIO;
    d = get_deg(-ox, oy);
    ds = get_distance(ox, oy);
    st->mx = -(float)sctbl_shared(d)     * SHOT_SPEED / (FIELD_SCREEN_RATIO * 256);
    st->my =  (float)sctbl_shared(d + 256) * SHOT_SPEED / (FIELD_SCREEN_RATIO * 256);
    st->d = (float)d * 360 / 1024;
    st->color = color;
    st->cnt = ds / SHOT_SPEED;
    st->width = 0.07f;
    st->height = 0.1f;
}

void moveShots(void)
{
    int i;
    Shot* st;
    if (mode != IKA_MODE && mode != GW_MODE) return;
    for (i = 0; i < SHOT_MAX; i++) {
        if (shots[i].cnt < 0) continue;
        st = &shots[i];
        st->x += st->mx / 2;
        st->y += st->my / 2;
        st->height += SHOT_HEIHGT_SPEED / 2;
        st->cnt--;
        if (st->cnt < 0) {
            if (mode == IKA_MODE) boss_damage(64);
            else if (mode == GW_MODE) boss_damage(30);
        }
    }
}

void drawShots(void)
{
    int i;
    if (mode != IKA_MODE && mode != GW_MODE) return;
    for (i = 0; i < SHOT_MAX; i++) {
        if (shots[i].cnt < 0) continue;
        if (getenv("SHOT_TRACE"))
            fprintf(stderr, "[shot] draw %d pos=(%d,%d) d=%d col=%d\n",
                    i, (int)shots[i].x, (int)shots[i].y, (int)shots[i].d, shots[i].color);
        d2_shot(shots[i].x, shots[i].y, shots[i].d, shots[i].color,
                shots[i].width, shots[i].height);
    }
}

/* foe.cc: moveFoe 里的 IKA/GW 分支 */
int shots_foe_hit(Foe* fe)
{
    int sdx, sdy, sd;
    if (mode == IKA_MODE) {
        sdx = fe->x - ship.x; sdy = fe->y - ship.y;
        sd = get_distance(sdx, sdy);
        if (sd < ship.fldWdt && fe->color == ship.color) {
            add_score(100);
            ship.absEng++;
            return 1;
        }
    } else if (mode == GW_MODE) {
        if (ship.rfCnt > 0) {
            sdx = fe->x - ship.x; sdy = fe->y - ship.y;
            sd = get_distance(sdx, sdy);
            if (sd < ship.rfWdt) {
                add_score(100);
                ship.reflects = 1;
                addShot(fe->x, fe->y, boss_get_x() - fe->x, boss_get_y() - fe->y, 2);
                return 1;
            }
        }
    }
    return 0;
}
