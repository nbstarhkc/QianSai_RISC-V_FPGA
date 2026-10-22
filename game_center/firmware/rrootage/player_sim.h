/* player_sim.h — 自机与激光（ship.c / laser.c 的移植）。
 *
 * 输入层：仿真里没有键盘，`player_move(tick, shoot)` 用 shoot=1 表示"按住射击键"，
 * 方向键不按（自机停在初始位）。这与原版截图里的自机状态一致（底部中央 + 激光柱）。
 */
#ifndef PLAYER_SIM_H
#define PLAYER_SIM_H

#include "foe_sim.h"

#define LASER_MAX 64
#define SHIP_INVINCIBLE_CNT_BASE 240

typedef struct {
    int x, y;                 /* pos（1/10000 屏幕像素） */
    int bombPosX, bombPosY;
    int cnt, laserCnt;
    int speed;
    int invCnt;
    int bombCnt, bombWdt;
    int grzCnt, grzInvCnt, rollingCnt, grzWdt, grzf;
    int d;                    /* 原版是 float，每帧 +2.8；这里放大 256 倍存整数 */
    int color, colorChgCnt, fldWdt, absEng;
    int rfCnt, rfMtr, rfMtrDec, rfWdt, reflects;
} Ship;

typedef struct {
    int y;
    int color;
    int cnt;
} Laser;

extern Ship ship;
extern Laser lasers[LASER_MAX];
extern int laserWidth;
extern int bonusScore, bomb, bombUsed;

void player_init(int mode);
void player_move(int shoot);
/* 输入：dx/dy ∈ {-1,0,1}（屏幕方向，+y 向下），shoot=1 表示按住射击键。
 * 不调用则保持 PC 仿真的老行为（不动 + 常按射击）。 */
void player_set_input(int dx, int dy, int shoot);
/* 受击/死亡/命数（原版 foe.cc + ship.c + attractmanager.c 的口径） */
void player_destroy(void);          /* destroyShip：无敌期内无效；掉命、清弹、可能 gameOver */
int  player_foe_hit(Foe* fe);       /* 子弹×自机 碰撞 + IKA/GW 分支；1 = 吃掉这颗弹 */
extern int shipUsed, lives, gameOver;
void player_add_laser(void);
void player_move_lasers(void);
int player_ship_deg256(void);       /* 角度乘256，与ship.d同精度 */

#endif /* PLAYER_SIM_H */
