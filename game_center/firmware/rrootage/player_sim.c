/* player_sim.c — ship.c / laser.c 的移植（自机 + 激光柱）。
 *
 * 移植范围：initShip / resetPlayer / moveShip 的无输入分支（速度恢复、无敌计数、
 * ship.d 自旋、炸弹计时）+ laser.c 的全部（addLaser/moveLasers 的命中与衰变）。
 * 省略：方向键移动（仿真里自机停在初始位）、PSY/IKA/GW 的模式分支（只用 NORMAL_MODE
 * 的那条）、playChunk/haltChunk 音效。
 *
 * boss 的三个接口由 boss_sim.c 提供（checkHitDownside/checkHitUpside/damageBossLaser），
 * 与原版 laser.c 的调用点一一对应。
 */
#include "player_sim.h"
#include "frag_sim.h"
#include "rr_wide.h"
#include "shot_sim.h"     /* 模式常量 NORMAL/PSY/IKA/GW（与 boss_sim.c 同值） */

#include <string.h>

Ship ship;
Laser lasers[LASER_MAX];
int laserWidth = 0;
int bonusScore;
int bomb;
int bombUsed = 0;

static int laserCnt = 0;
static int laserIdx = LASER_MAX;
static int laserColor = 0;
static int laserAdded = 0;

static int ikaBtn2f = 0;    /* ship.c 的 btn2f：初始 0，松开一次才允许换色 */

/* ---- 输入层（原版 ship.c 的 getPadState -> shipMv[8] 那段） ----
 * PC 仿真保持 dx=dy=0（自机不动，与之前的对拍口径一致）；板端每帧由 UART 按键喂。 */
#define SHIP_FIELD_WIDTH 1024
#define SHIP_SCREEN_EDGE_WIDTH 3
static int shipMv[8][2] = {
    { 0, -256 }, { 181, -181 }, { 256, 0 }, { 181, 181 },
    { 0, 256 }, { -181, 181 }, { -256, 0 }, { -181, -181 },
};
static int g_in_dx, g_in_dy;    /* -1/0/+1，屏幕方向：+x 右，+y 下 */
static int g_in_shoot = 1;

void player_set_input(int dx, int dy, int shoot)
{
    g_in_dx = dx; g_in_dy = dy; g_in_shoot = shoot;
}

/* boss_sim.c 提供 */
int  boss_check_hit_downside(int x);
int  boss_check_hit_upside(void);
void boss_damage_laser(int cnt);

#define SHIP_SPEED 1000
#define SHIP_SLOW_SPEED 500
#define SHIP_SLOW_DOWN 50
#define LASER_SPEED 4096
#define LASER_WIDTH 4800
#define LASER_WIDTH_ADD 480
#define LASER_COLOR_SPEED 12

void player_init(int mode)
{
    ship.x = 0;
    ship.y = FIELD_HEIGHT_8 / 5 * 2;
    ship.cnt = 0; ship.laserCnt = 0;
    ship.invCnt = SHIP_INVINCIBLE_CNT_BASE;
    ship.bombCnt = 0;
    ship.d = 0;
    ship.grzCnt = 0;
    ship.color = ship.colorChgCnt = 0;
    ship.fldWdt = 8000;
    ship.absEng = 0;
    ship.rollingCnt = ship.grzf = ship.grzInvCnt = 0;
    ship.grzWdt = 5000;
    ship.rfCnt = ship.rfMtrDec = 0;
    ship.rfMtr = 2000;
    ship.reflects = 0;
    ship.bombPosX = ship.bombPosY = 0;
    ship.bombWdt = 0;
    bomb = 3;
    bombUsed = 0;
    bonusScore = 10;
    switch (mode) {
    case 0: ship.speed = SHIP_SPEED; break;      /* NORMAL */
    case 1: ship.speed = SHIP_SLOW_SPEED; break; /* PSY */
    default: ship.speed = 800; break;
    }
    {
        int i;
        for (i = 0; i < LASER_MAX; i++) lasers[i].cnt = NOT_EXIST;
    }
    laserWidth = laserCnt = 0;
    laserIdx = LASER_MAX;
    laserColor = 0;
    laserAdded = 0;
    ikaBtn2f = 0;
    ship.invCnt = SHIP_INVINCIBLE_CNT_BASE;   /* 开局给一段无敌 */
}

int player_ship_deg256(void) { return ship.d; }

void player_add_laser(void)
{
    int i;
    for (i = 0; i < LASER_MAX; i++) {
        laserIdx--; if (laserIdx < 0) laserIdx = LASER_MAX - 1;
        if (lasers[laserIdx].cnt == NOT_EXIST) break;
    }
    if (i >= LASER_MAX) return;
    lasers[laserIdx].y = LASER_SPEED;
    lasers[laserIdx].color = laserColor;
    laserColor -= LASER_COLOR_SPEED; laserColor &= 255;
    lasers[laserIdx].cnt = 0;
    laserWidth += LASER_WIDTH_ADD;
    if (laserWidth > LASER_WIDTH) laserWidth = LASER_WIDTH;
    laserAdded = 1;
}

/* ---------------- 受击 / 死亡 / 命数（原版 foe.cc + ship.c + attractmanager.c） -------------
 * foe.cc:194  #define SHIP_HIT_WIDTH 300*300
 * ship.c:40   #define SHIP_INVINCIBLE_CNT_BASE 240
 * attractmanager.c:150  left = 2（initGameStateFirst）；标题演示时 left = -1
 */
#define SHIP_INVINCIBLE_CNT_BASE 240
#define SHIP_HIT_WIDTH 90000        /* 300*300 */
#define GRZ_WIDTH_ 5000
int shipUsed = 0;
int lives = 2;                      /* 原版 left：残机 */
int gameOver = 0;                   /* decrementShip() 返回 1 时置位，由壳切到 GAMEOVER */

/* ship.c: resetPlayer（死亡后重置自机状态；注意不动 ship.pos） */
static void player_reset_state(void)
{
    bonusScore = 10;
    bomb = 3;
    ship.grzInvCnt = ship.rollingCnt = ship.grzf = 0;
    ship.grzWdt = GRZ_WIDTH_;
    ship.absEng = 0;
    ship.rfCnt = ship.rfMtrDec = 0;
    ship.rfMtr = 2000;                  /* RF_METER_MAX（本文件下方定义，这里先用字面量） */
    ship.reflects = 0;
}

void foe_clear_zako(void);           /* foe.cc: clearFoesZako */

/* ship.c: destroyShip（status != IN_GAME 的判断由壳负责） */
void player_destroy(void)
{
    if (ship.invCnt > 0 || ship.grzInvCnt > 0) return;
    /* Q(v) 是 boss_sim.c 里的 static 函数，这里直接写换算（同式） */
    frag_add_ship((fix_t)rr_mul_div(ship.x, 281474976710656LL, FIELD_SCREEN_RATIO),
                  (fix_t)-rr_mul_div(ship.y, 281474976710656LL, FIELD_SCREEN_RATIO));
    shipUsed++;
    player_reset_state();
    lives--;
    if (lives < 0) {
        gameOver = 1;
    } else {
        ship.invCnt = SHIP_INVINCIBLE_CNT_BASE;
        foe_clear_zako();
    }
}

int shots_foe_hit(Foe* fe);          /* shot_sim.c：IKA 吸收 / GW 反射 */

/* Swept hit test: 64-bit intermediates keep fast bullets from overflowing.
 * Distance to a segment divides the squared projection by length squared once. */
extern int mode;
int player_foe_hit(Foe* fe)
{
    if(mode!=0 && shots_foe_hit(fe))return 1;
    { int64_t adx=(int64_t)fe->x-ship.x, ady=(int64_t)fe->y-ship.y;
      if(adx<0)adx=-adx; if(ady<0)ady=-ady;
      if(adx>8000 || ady>8000) return 0; }
    int64_t bmx=(fe->x-fe->px)>>2,bmy=(fe->y-fe->py)>>2;
    int64_t sx=(ship.x-fe->px)>>2,sy=(ship.y-fe->py)>>2;
    int64_t length=bmx*bmx+bmy*bmy,projection=bmx*sx+bmy*sy;
    int64_t distance=sx*sx+sy*sy;
    if(projection>=length){sx-=bmx;sy-=bmy;distance=sx*sx+sy*sy;}
    else if(projection>0)distance-=projection*projection/length;
    if(distance<SHIP_HIT_WIDTH){player_destroy();return 1;}
    return 0;
}

/* ship.c: moveShip 的无输入分支（本仿真没有方向键；按下位的模式分支照抄） */
#define COLOR_CHG_CNT 20
#define ABSENG_CNT    1
#define FLD_WIDTH     8000
#define RF_WIDTH      10000
#define RF_METER_MAX  2000
#define RF_METER_DEC  50
#define RF_METER_INC  5
#define RF_CNT        120

extern int mode;                                 /* boss_sim.c */
void addShot(int x, int y, int ox, int oy, int color);   /* shot_sim.c */
int  boss_get_x(void);
int  boss_get_y(void);


void player_move(int shoot)
{
    /* 激光柱：原版 laser.c 由 NORMAL/PSY 的射击键驱动；IKA/GW 的射击键是技能 */
    shoot = g_in_shoot;      /* 板端由 UART 按键决定，PC 端默认常按 */
    /* ship.c: moveShip 的方向映射（pad -> sd -> shipMv[sd]） */
    {
        int sd = -1;
        if (g_in_dx > 0) sd = 2;
        if (g_in_dx < 0) sd = 6;
        if (g_in_dy > 0) {
            switch (sd) { case 2: sd = 3; break; case 6: sd = 5; break; default: sd = 4; break; }
        }
        if (g_in_dy < 0) {
            switch (sd) { case 2: sd = 1; break; case 6: sd = 7; break; default: sd = 0; break; }
        }
        if (sd >= 0) {
            ship.x += (ship.speed * shipMv[sd][0]) >> 8;
            ship.y += (ship.speed * shipMv[sd][1]) >> 8;
            if (ship.x < -FIELD_WIDTH_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)
                ship.x = -FIELD_WIDTH_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;
            else if (ship.x > FIELD_WIDTH_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)
                ship.x = FIELD_WIDTH_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;
            if (ship.y < -FIELD_HEIGHT_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)
                ship.y = -FIELD_HEIGHT_8 / 2 + SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;
            else if (ship.y > FIELD_HEIGHT_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH)
                ship.y = FIELD_HEIGHT_8 / 2 - SHIP_FIELD_WIDTH * SHIP_SCREEN_EDGE_WIDTH;
        }
    }
    if (mode == NORMAL_MODE || mode == PSY_MODE) {
        if (shoot) { player_add_laser(); ship.laserCnt++; }
        else ship.laserCnt = 0;
    } else {
        ship.laserCnt = 0;
    }
    if (ship.invCnt > 0) ship.invCnt--;
    if (ship.bombCnt > 0) ship.bombCnt++;

    switch (mode) {
    case PSY_MODE:
        if (ship.rollingCnt > 0) {
            ship.rollingCnt--;
            if (ship.speed < SHIP_SPEED) ship.speed += SHIP_SLOW_DOWN;
        } else if (ship.speed < SHIP_SLOW_SPEED) {
            ship.speed += SHIP_SLOW_DOWN;
        } else if (ship.speed > SHIP_SLOW_SPEED) {
            ship.speed -= SHIP_SLOW_DOWN;
        }
        ship.d = (ship.d + (int)(2.8f * 256.0f)) & 0xFFFF;
        break;
    case IKA_MODE:
        if (shoot && ikaBtn2f && ship.colorChgCnt <= 0) {
            ship.colorChgCnt = COLOR_CHG_CNT;
            ikaBtn2f = 0;
        }
        if (!shoot) ikaBtn2f = 1;
        if (ship.colorChgCnt > 0) {
            ship.colorChgCnt--;
            if (ship.colorChgCnt == COLOR_CHG_CNT / 2) ship.color ^= 1;
            if (ship.colorChgCnt < COLOR_CHG_CNT / 2)
                ship.fldWdt = (COLOR_CHG_CNT / 2 - ship.colorChgCnt) * FLD_WIDTH / (COLOR_CHG_CNT / 2);
            else
                ship.fldWdt = (ship.colorChgCnt - COLOR_CHG_CNT / 2) * FLD_WIDTH / (COLOR_CHG_CNT / 2);
        }
        if (ship.absEng >= ABSENG_CNT) {
            ship.absEng -= ABSENG_CNT;
            addShot(ship.x, ship.y,
                    boss_get_x() - ship.x, boss_get_y() - ship.y, ship.color);
        }
        ship.d = (ship.d + (int)(1.5f * 256.0f)) & 0xFFFF;
        break;
    case GW_MODE:
        if (shoot) {
            if (ship.rfMtr >= RF_METER_MAX) {
                ship.rfMtrDec += RF_METER_DEC;
                if (ship.rfMtrDec >= RF_METER_MAX) {
                    ship.rfMtrDec = ship.rfMtr = 0;
                    ship.rfCnt = RF_CNT;
                    ship.invCnt = 150;
                }
            }
        } else {
            ship.rfMtrDec = 0;
        }
        if (ship.rfCnt > 0) {
            if (ship.rfCnt > 20) ship.rfWdt = RF_WIDTH * (ship.rfCnt - 20) / 200 + RF_WIDTH / 2;
            else                 ship.rfWdt = RF_WIDTH * (20 - ship.rfCnt) / 8 + RF_WIDTH / 2;
            ship.rfCnt--;
        } else if (ship.rfMtr < RF_METER_MAX) {
            ship.rfMtr += RF_METER_INC;
            if (ship.rfMtr >= RF_METER_MAX) ship.rfMtr = RF_METER_MAX;
        }
        if (ship.reflects) ship.reflects = 0;
        ship.d = (ship.d + (int)(3.2f * 256.0f)) & 0xFFFF;
        break;
    default:    /* NORMAL_MODE */
        ship.d = (ship.d + (int)(2.8f * 256.0f)) & 0xFFFF;   /* 原版 ship.d += 2.8（度） */
        break;
    }
    ship.cnt++;
    (void)ikaBtn2f;
}

void player_move_lasers(void)
{
    int i;
    int ry, huy, hdy;
    if (!laserAdded) {
        laserWidth -= LASER_WIDTH_ADD;
        if (laserWidth < 0) {
            laserWidth = 0;
            for (i = 0; i < LASER_MAX; i++) lasers[i].cnt = NOT_EXIST;
            return;
        }
    } else {
        laserAdded = 0;
    }
    hdy = boss_check_hit_downside(ship.x);
    huy = boss_check_hit_upside();
    for (i = 0; i < LASER_MAX; i++) {
        Laser* ls;
        if (lasers[i].cnt == NOT_EXIST) continue;
        if (lasers[i].cnt == -1) { lasers[i].cnt = NOT_EXIST; continue; }
        ls = &lasers[i];
        ls->y -= LASER_SPEED;
        ry = ship.y + ls->y;
        if (huy < ry && ry < hdy) {
            boss_damage_laser(ls->cnt);
            if ((laserCnt & 3) == 0) {
                frag_add_laser(ship.x, -ship.y - ls->y, LASER_WIDTH);
            }
            ls->cnt = -1;
            continue;
        }
        if (ry < -FIELD_HEIGHT_8 / 2) { ls->cnt = NOT_EXIST; continue; }
        ls->cnt++;
    }
    laserCnt++;
}
