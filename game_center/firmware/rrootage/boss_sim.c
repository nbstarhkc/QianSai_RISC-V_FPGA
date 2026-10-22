#include "rr_wide.h"
/* boss_sim.c — rRootage boss 弹幕驱动（boss.cc 的定点移植）+ 逐帧场景输出。
 *
 * 范围：
 *   createBoss      电池组布局 / 树与翼 RNG / attack 表 / 移动路径（RNG 顺序逐字复刻）
 *   moveBoss        patternCnt 换弹幕、setFoeBattery、移动、状态机
 *                   (CREATING/ATTACKING/CHANGE/LAST_ATTACK/DESTROIED/DESTROIED_END)、
 *                   handleLimiter/allLmtOn、damageBoss 的 shield 逻辑
 *   setFoeBattery   → foe_sim 的 foe_add_battery
 * 不包含：碎片（addBossTreeFrag → frag.c）、计分、音效、IKA/GW 模式、morph 多重形态的
 *         渲染细节（数据已带出）。
 *
 * 输出（stdout，文本，供 tools/render_sim.py 渲染成 PNG）：
 *   H <mode> <rank> <round> <seed> <frames>
 *   C <nBatteryGroup> ...            创建后一次性：boss 形状（树/翼/端点）
 *   T <tick> <nfoes> <state> <bx> <by> <bd> <shield> <cnt> <r> <g> <b>
 *   B <x> <y> <d> <shapeType> <shape> <color> <sizeFix> <cnt>     # 子弹
 *   Z <tree> <node> <wingSize>                                    # 树节点翼板 size
 *   Y <tree> <ep> <eWingSize>                                     # 端点翼板 size
 * 坐标：x/y 为 1/10000 屏幕像素单位（同原版 foe->pos），d 为 1024 角度单位。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "foe_sim.h"
#include "frag_sim.h"
#include "player_sim.h"

/* 板端 rr_board.h 先定义了 RR_TRACE（走串口）；PC 端就是静默。 */
#ifndef RR_TRACE
#define RR_TRACE(...) ((void)0)
#endif

/* ---------------- 常量（boss.h / boss.cc） ---------------- */
#define BOSS_INITIAL_X 0
#define BOSS_INITIAL_Y (-FIELD_HEIGHT_8 / 3)
#define BOSS_PATTERN_CHANGE_CNT 100
#define BOSS_SHIELD 30000
#define BOSS_SHIELD_MAX 70000
#define BOSS_TIMER_COUNT_UP 17
#define BOSS_TIME_UP (1000 * 90)
#define TREE_MAX_LENGTH 5
#define BATTERY_GROUP_MAX 10
#define BATTERY_MAX 3
#define BATTERY_PATTERN_MAX 6
#define MOVE_POINT_MAX 4
#define COLLISION_NUM 5

#define CREATING 0
#define ATTACKING 1
#define CHANGE 2
#define LAST_ATTACK 3
#define DESTROIED 4
#define DESTROIED_END 5

#define NORMAL_BARRAGE 0
#define REVERSIBLE_BARRAGE 1
#define MORPH_BARRAGE 2
#define SIMPLE_BARRAGE 3
#define MORPH_HEAVY_BARRAGE 4
#define PSY_MORPH_BARRAGE 5
#define NOT_EXIST_BARRAGE (-1)

#define NORMAL_MODE 0
#define PSY_MODE 1
#define IKA_MODE 2
#define GW_MODE 3

int mode = NORMAL_MODE;

/* ---------------- barrage 表（barragemanager.cc 的下标语义） ---------------- */
static const char* BARRAGE_DIR_NAME[6] = {
    "normal", "reversible", "morph", "simple", "morph_heavy", "psy"
};
static int g_barrage_num[6];
static int g_barrage_idx[6][64];

#ifdef RR_BOARD
#include "rr_board.h"
#include "barrage_table.h"
/* 板端：PC 版是从 manifest 文件里填的这张表（弹幕模式 -> 解析索引）。
 * 板端直接按预烘表填，顺序与 rr_assets_load 的解析顺序一致。 */
void boss_barrage_table_board(void)
{
    int b, k;
    for (b = 0; b < 6; b++) g_barrage_num[b] = 0;
    for (k = 0; k < (int)RR_BARRAGE_COUNT; k++) {
        for (b = 0; b < 6; b++) {
            if (strcmp(BARRAGE_DIR_NAME[b], g_rr_barrage[k].mode) == 0
                && g_barrage_num[b] < 64) {
                g_barrage_idx[b][g_barrage_num[b]] = k;
                g_barrage_num[b]++;
            }
        }
    }
    rr_printf("[rr] barrage per mode: %d %d %d %d %d %d\n",
              g_barrage_num[0], g_barrage_num[1], g_barrage_num[2],
              g_barrage_num[3], g_barrage_num[4], g_barrage_num[5]);
}
#endif

/* ---------------- 结构（boss.h） ---------------- */
typedef struct {
    int barrageType, barrageIdx;
    fix_t rank;
    int xReverse, xrAlter;
    int morphIdx[MORPH_PATTERN_MAX];
    int morphCnt, morphHalf, morphType;
    fix_t morphRank, speedRank;
    int ikaType;
} Attack;

typedef struct { Foe* foe; int x, y; } Battery;

typedef struct {
    int color;
    int bulletShape[BULLET_TYPE_NUM];
    fix_t bulletSize[BULLET_TYPE_NUM];
} BatteryShape;

typedef struct {
    Attack attack[BATTERY_PATTERN_MAX];
    Battery battery[BATTERY_MAX];
    int batteryNum;
    BatteryShape shape;
    Limiter limiter;
} BatteryGroup;

#define BOSS_WING_MAX 2
typedef struct {
    fix_t x[BOSS_WING_MAX][2], y[BOSS_WING_MAX][2], z[BOSS_WING_MAX][2];
    /* float 镜像：板端 (float)int64 是 libgcc 的 __floatdisf（软件、上百周期），
     * 渲染每帧要转几百次 —— 几何静态，建 boss 时转一次存这里。 */
    float fx[BOSS_WING_MAX][2], fy[BOSS_WING_MAX][2], fz[BOSS_WING_MAX][2];
    /* s16.16 世界坐标镜像（去浮点用）：渲染路径只读这一份 */
    int32_t qx[BOSS_WING_MAX][2], qy[BOSS_WING_MAX][2], qz[BOSS_WING_MAX][2];
    int wingNum;
    fix_t size;
} BossWing;

typedef struct {
    fix_t x[TREE_MAX_LENGTH], y[TREE_MAX_LENGTH], z[TREE_MAX_LENGTH];
    fix_t ex[BATTERY_MAX], ey[BATTERY_MAX], ez[BATTERY_MAX];
    /* float 镜像（见 BossWing 的注释）：[0..2] = x,y,z */
    float fp[TREE_MAX_LENGTH][3];
    float fex[BATTERY_MAX][3];
    int32_t qfp[TREE_MAX_LENGTH][3];      /* s16.16 世界坐标镜像（去浮点用） */
    int32_t qfex[BATTERY_MAX][3];
    BossWing wing[TREE_MAX_LENGTH], eWing[BATTERY_MAX];
    int posNum, epNum;
    int diffuse;
} BossTree;

typedef struct {
    BossTree tree[BATTERY_GROUP_MAX];
    int r, g, b;
    int diffuse;
} BossShape;

typedef struct {
    Attack topAttack[BATTERY_PATTERN_MAX];
    Battery topBattery;
    Limiter topLimiter;
    BatteryShape shape;
    BatteryGroup batteryGroup[BATTERY_GROUP_MAX];
    int batteryGroupNum;
    int x, y, d;
    int mpx[MOVE_POINT_MAX], mpy[MOVE_POINT_MAX];
    int mpNum, mpIdx;
    int speed, md;
    int onRoute;
    int patternIdx, patternNum;
    int patternCnt, patternLgt;
    int color;
    int bulletShape[BULLET_TYPE_NUM];
    fix_t bulletSize[BULLET_TYPE_NUM];
    int collisionX[COLLISION_NUM], collisionY[COLLISION_NUM], collisionYUp;
    int shield, patternChangeShield;
    int damaged, damageCnt, cnt;
    int state, stateCnt;
    int r, g, b;
} Boss;

Boss boss;                 /* 壳要读 state/shield 等 */
BossShape bossShape;
static int bossTimer;
static int allLmtOn = 0;
static int bossDstBaseTime;

/* num/den 的 Q16.48（向零截断），128 位中间值；替代原来的 double 转换。 */
static fix_t Q(double v) { return (fix_t)(v * 281474976710656.0); }   /* 2^48 */
static fix_t Qd(int64_t num, int64_t den)
{
    int neg;
    uint64_t un, ud, q;
    rr_u128v n;
    if (den == 0) return 0;
    neg = ((num < 0) != (den < 0));
    un = (uint64_t)(num < 0 ? -num : num);
    ud = (uint64_t)(den < 0 ? -den : den);
    n = rr_u128_mul(un, (uint64_t)FIX_ONE);
    q = rr_u128_div64(n, ud, 0);
    return (fix_t)(neg ? -(int64_t)q : (int64_t)q);
}

/* ---------------- 形状生成（boss.cc） ---------------- */
static void setBatteryGroupPos(BatteryGroup* right, BatteryGroup* left, int cx, int cy)
{
    int r, i, x, y, bn;
    int d, ox, oy;
    bn = right->batteryNum;
    if (randN(4) == 0) {
        r = randN(5000) + 5000;
        d = randN(1024);
        for (i = 0; i < bn; i++, d += 1024 / bn) {
            d &= 1023;
            x = cx + ((sctbl_shared(d) * r) >> 8);
            y = cy + ((sctbl_shared(d + 256) * r) >> 8);
            right->battery[i].x = x; right->battery[i].y = y;
            left->battery[i].x = -x; left->battery[i].y = y;
        }
    } else {
        r = randN(4000) + 4000;
        d = randN(1024);
        ox = ((sctbl_shared(d) * r) >> 8);
        oy = ((sctbl_shared(d + 256) * r) >> 8);
        x = cx - (bn - 1) * ox / 2;
        y = cy - (bn - 1) * oy / 2;
        for (i = 0; i < bn; i++) {
            x += ox; y += oy;
            right->battery[i].x = x; right->battery[i].y = y;
            left->battery[i].x = -x; left->battery[i].y = y;
        }
    }
}

static void setBossWing(BossWing* lw, BossWing* rw, int size, int num)
{
    int i, j;
    lw->wingNum = rw->wingNum = num;
    lw->size = rw->size = 0;
    for (i = 0; i < num; i++) {
        for (j = 0; j < 2; j++) {
            lw->x[i][j] = Qd(randN(size / 2) + size / 2, FIELD_SCREEN_RATIO) * (randN(2) * 2 - 1);
            lw->y[i][j] = Qd(randN(size / 2) + size / 2, FIELD_SCREEN_RATIO) * (randN(2) * 2 - 1);
            lw->z[i][j] = Qd(randN(size / 2) + size / 2, FIELD_SCREEN_RATIO) * (randN(2) * 2 - 1);
            rw->x[i][j] = -lw->x[i][j];
            rw->y[i][j] = lw->y[i][j];
            rw->z[i][j] = lw->z[i][j];
            lw->fx[i][j] =  (float)lw->x[i][j] * (1.0f / 281474976710656.0f);
            lw->fy[i][j] =  (float)lw->y[i][j] * (1.0f / 281474976710656.0f);
            lw->fz[i][j] =  (float)lw->z[i][j] * (1.0f / 281474976710656.0f);
            rw->fx[i][j] = -lw->fx[i][j];
            rw->fy[i][j] =  lw->fy[i][j];
            rw->fz[i][j] =  lw->fz[i][j];
            lw->qx[i][j] = (int32_t)(lw->x[i][j] >> 32);
            lw->qy[i][j] = (int32_t)(lw->y[i][j] >> 32);
            lw->qz[i][j] = (int32_t)(lw->z[i][j] >> 32);
            rw->qx[i][j] = -lw->qx[i][j];
            rw->qy[i][j] =  lw->qy[i][j];
            rw->qz[i][j] =  lw->qz[i][j];
        }
    }
}

static void setBossTree(BatteryGroup* bg, BossTree* left, BossTree* right)
{
    int cx, cy, tn, bn, x, y;
    int i;
    left->diffuse = right->diffuse = 0;
    bn = bg->batteryNum;
    left->epNum = right->epNum = bn;
    cx = cy = 0;
    for (i = 0; i < bn; i++) {
        cx += bg->battery[i].x; cy += bg->battery[i].y;
        left->ex[i] = Qd(bg->battery[i].x, FIELD_SCREEN_RATIO);
        left->ey[i] = Qd(bg->battery[i].y, FIELD_SCREEN_RATIO);
        left->ez[i] = 0;
        right->ex[i] = -Qd(bg->battery[i].x, FIELD_SCREEN_RATIO);
        right->ey[i] = Qd(bg->battery[i].y, FIELD_SCREEN_RATIO);
        right->ez[i] = 0;
        setBossWing(&(left->eWing[i]), &(right->eWing[i]), 5000, 1);
    }
    cx /= bn; cy /= bn;
    cx /= 2; cy /= 2;
    tn = 2 + randN(TREE_MAX_LENGTH - 2);
    left->posNum = right->posNum = tn + 1;
    x = y = 0; cx /= tn; cy /= tn;
    for (i = 0; i <= tn; i++) {
        if (i == 0) {
            left->x[i] = left->y[i] = left->z[i] = 0;
        } else {
            left->x[i] = Qd(x + randNS(2000), FIELD_SCREEN_RATIO);
            left->y[i] = Qd(y + randNS(2000), FIELD_SCREEN_RATIO);
            left->z[i] = Qd(randNS(3000), FIELD_SCREEN_RATIO);
        }
        right->x[i] = -left->x[i];
        right->y[i] = left->y[i];
        right->z[i] = left->z[i];
        x += cx; y += cy;
        setBossWing(&(left->wing[i]), &(right->wing[i]), 10000, 2);
    }
    {   /* float 镜像：骨架点与端点（渲染只读这些）*/
        int m;
        for (m = 0; m <= tn && m < TREE_MAX_LENGTH; m++) {
            left->fp[m][0]  =  (float)left->x[m]  * (1.0f / 281474976710656.0f);
            left->fp[m][1]  =  (float)left->y[m]  * (1.0f / 281474976710656.0f);
            left->fp[m][2]  =  (float)left->z[m]  * (1.0f / 281474976710656.0f);
            right->fp[m][0] = -left->fp[m][0];
            right->fp[m][1] =  left->fp[m][1];
            right->fp[m][2] =  left->fp[m][2];
            left->qfp[m][0] = (int32_t)(left->x[m] >> 32);
            left->qfp[m][1] = (int32_t)(left->y[m] >> 32);
            left->qfp[m][2] = (int32_t)(left->z[m] >> 32);
            right->qfp[m][0] = -left->qfp[m][0];
            right->qfp[m][1] =  left->qfp[m][1];
            right->qfp[m][2] =  left->qfp[m][2];
        }
        for (m = 0; m < bn; m++) {
            left->fex[m][0]  =  (float)left->ex[m]  * (1.0f / 281474976710656.0f);
            left->fex[m][1]  =  (float)left->ey[m]  * (1.0f / 281474976710656.0f);
            left->fex[m][2]  =  (float)left->ez[m]  * (1.0f / 281474976710656.0f);
            right->fex[m][0] = -left->fex[m][0];
            right->fex[m][1] =  left->fex[m][1];
            right->fex[m][2] =  left->fex[m][2];
            left->qfex[m][0] = (int32_t)(left->ex[m] >> 32);
            left->qfex[m][1] = (int32_t)(left->ey[m] >> 32);
            left->qfex[m][2] = (int32_t)(left->ez[m] >> 32);
            right->qfex[m][0] = -left->qfex[m][0];
            right->qfex[m][1] =  left->qfex[m][1];
            right->qfex[m][2] =  left->qfex[m][2];
        }
    }
}

/* ---------------- attack 表（boss.cc setAttackIndex/setAttackRank） ---------------- */
static fix_t baseSize[3];   /* boss.cc: {0.4, 0.36, 0.3}，运行时定点初始化 */
static int shapePtn[3][8] = { {3, 2,4,6}, {5, 0,2,3,4,5}, {4, 0,1,4,5} };

static void setBatteryShape(BatteryShape* shape)
{
    int i;
    if (mode == IKA_MODE) {
        shape->color = randN(2);
    } else {
        shape->color = randN(BULLET_COLOR_NUM);
    }
    for (i = 0; i < BULLET_TYPE_NUM; i++) {
        if (mode == IKA_MODE) {
            shape->bulletShape[i] = randN(2);
            shape->bulletSize[i] = bml_f_mul(baseSize[i], Qd(256 + randN(72), 256));
        } else {
            shape->bulletShape[i] = shapePtn[i][randN(shapePtn[i][0] + 1)];
            shape->bulletSize[i] = bml_f_mul(baseSize[i], Qd(224 + randN(96), 256));
        }
    }
}

static void setAttackIndex(Attack* at, int center)
{
    int i;
    if (center) {
        switch (randN(3)) {
        case 0: case 1: at->barrageType = NORMAL_BARRAGE; break;
        case 2: at->barrageType = SIMPLE_BARRAGE; break;
        }
    } else {
        switch (randN(2)) {
        case 0: at->barrageType = NORMAL_BARRAGE; break;
        case 1: at->barrageType = REVERSIBLE_BARRAGE; break;
        }
    }
    at->xReverse = randN(2) * 2 - 1;
    if (at->barrageType == REVERSIBLE_BARRAGE && randN(4) == 0) {
        at->xrAlter = 1;
    } else {
        at->xrAlter = 0;
    }
    at->barrageIdx = randN(g_barrage_num[at->barrageType]);
    for (i = 0; i < MORPH_PATTERN_MAX; i++) {
        at->morphIdx[i] = randN(g_barrage_num[MORPH_BARRAGE]);
    }
    if (at->barrageType != SIMPLE_BARRAGE && randN(4) == 0) at->morphHalf = 1;
    else at->morphHalf = 0;
    if (mode == IKA_MODE) {
        int ir = randN(8), it;
        if (center) {
            if (ir < 4) it = 1 /*IKA_ALTERNATE*/;
            else if (ir < 7) it = 3 /*IKA_ALTERNATE_SHOT*/;
            else it = 2 /*IKA_HALF*/;
        } else {
            if (ir < 3) it = 0 /*IKA_FIX*/;
            else if (ir < 6) it = 1;
            else it = 3;
        }
        at->ikaType = it;
    }
}

static void setAttackRank(Attack* at, fix_t rank)
{
    if (rank <= Qd(3,10)) {
        at->rank = rank;
        at->morphCnt = 0;
        at->speedRank = FIX_ONE;
    } else {
        at->rank = bml_f_mul(rank, Qd(90 + randN(38), 256));
        if (at->rank > Qd(8,10)) {
            at->rank = bml_f_mul(Qd(2,10), Qd(randN(8) + 1, 8)) + Qd(8,10);
        }
        {
            fix_t r2 = bml_f_div(rank, at->rank + ((fix_t)2 << FIX_SHIFT));
            if (mode == IKA_MODE) {
                at->speedRank = bml_f_mul(foe_f_sqrt(r2), Qd(randN(80) + 256, 256));
            } else if (mode == GW_MODE) {
                at->speedRank = bml_f_mul(foe_f_sqrt(r2), Qd(randN(92) + 236, 256));
            } else {
                at->speedRank = bml_f_mul(foe_f_sqrt(r2), Qd(randN(128) + 192, 256));
            }
        }
        if (at->speedRank < Qd(8,10)) at->speedRank = Qd(8,10);
        at->morphRank = bml_f_div(rank, at->speedRank);
        at->morphCnt = 0;
        while (at->morphRank > FIX_ONE) {
            at->morphCnt++;
            at->morphRank = bml_f_div(at->morphRank, ((fix_t)3 << FIX_SHIFT));
        }
    }
    at->morphType = -1;
    if (at->barrageType == SIMPLE_BARRAGE) {
        if (at->morphCnt == 0) at->morphCnt++;
        at->morphType = MORPH_HEAVY_BARRAGE;
        at->morphIdx[(at->morphCnt - 1) & (MORPH_PATTERN_MAX - 1)] =
            randN(g_barrage_num[MORPH_HEAVY_BARRAGE]);
    }
    if (at->morphCnt == 0) {
        switch (mode) {
        case PSY_MODE:
            at->morphCnt = 1;
            at->morphType = PSY_MORPH_BARRAGE;
            at->morphIdx[0] = randN(g_barrage_num[PSY_MORPH_BARRAGE]);
            break;
        }
        at->morphRank = Qd(5,10) + Qd(1,10) * randN(6);
    }
    switch (mode) {
    case NORMAL_MODE:
        at->morphRank = bml_f_mul(at->morphRank, Qd(7,10));
        at->speedRank = bml_f_mul(at->speedRank, Qd(8,10));
        break;
    case PSY_MODE:
        at->speedRank = bml_f_mul(at->speedRank, Qd(72,100));
        break;
    case IKA_MODE:
        at->morphRank = bml_f_mul(at->morphRank, Qd(8,10));
        at->speedRank = bml_f_mul(at->speedRank, Qd(77,100));
        break;
    case GW_MODE:
        at->speedRank = bml_f_mul(at->speedRank, Qd(8,10));
        break;
    }
}

static void setAttack(Attack* at, fix_t rank, int center)
{
    setAttackIndex(at, center);
    setAttackRank(at, rank);
}

static void setFoeBattery(Boss* bs, Battery* bt, Attack* at,
                          BatteryShape* sp, Limiter* lt, int idx)
{
    int mrp[MORPH_PATTERN_MAX];
    int i, mi;
    int xr;
    if (at->barrageType == NOT_EXIST_BARRAGE) {
        bt->foe = NULL;
        return;
    }
    for (i = 0; i < MORPH_PATTERN_MAX; i++)
        mrp[i] = g_barrage_idx[MORPH_BARRAGE][at->morphIdx[i] % g_barrage_num[MORPH_BARRAGE]];
    if (at->morphType >= 0) {
        if (at->morphType == PSY_MORPH_BARRAGE) {
            mrp[0] = g_barrage_idx[at->morphType][at->morphIdx[0] % g_barrage_num[at->morphType]];
        } else {
            mi = (at->morphCnt - 1) & (MORPH_PATTERN_MAX - 1);
            mrp[mi] = g_barrage_idx[at->morphType][at->morphIdx[mi] % g_barrage_num[at->morphType]];
        }
    }
    xr = at->xReverse;
    if (at->xrAlter && (idx & 1) == 1) xr = -xr;
    if (getenv("BOSS_TRACE"))
        fprintf(stderr, "[setFoeBattery] type=%d idx=%d num=%d barrage=%d xr=%d morphRank=%.4f speedRank=%.4f\n",
                at->barrageType, at->barrageIdx, g_barrage_num[at->barrageType],
                g_barrage_idx[at->barrageType][at->barrageIdx], xr,
                (double)at->morphRank / 281474976710656.0,
                (double)at->speedRank / 281474976710656.0);
    { int program = g_barrage_idx[at->barrageType][at->barrageIdx];
      bt->foe = foe_add_battery(bs->x + bt->x, bs->y + bt->y, at->rank, 512, 0, xr,
                                mrp, at->morphCnt, at->morphHalf, at->morphRank, at->speedRank,
                                sp->color, sp->bulletShape, sp->bulletSize,
                                lt, at->ikaType, program); }
}

/* ---------------- createBoss ---------------- */
static void add_battery_group(Boss* b, int i, int num)
{
    b->batteryGroup[i].batteryNum = num;
}

void createBoss(int seed, fix_t rank, int round)
{
    int bn, bgn = 0, lbn, bgni = 0;
    int i, j;
    int wx, wy, cx, cy;
    /* 原版 initBoss() 会先把 boss.pos 设成初始位置，createBoss 的巡逻路径点
     * (mpx/mpy) 是"围绕 boss.y"生成的。独立工具 boss_sim 的 main 里做了这一步，
     * 但游戏（frame_sim/shell_sim）直接调 createBoss —— 于是路径点围绕 0 生成，
     * boss 一直待在屏幕正中而不是上方（实测重心 y≈248，原版 y≈82）。
     * 放在这里，对所有权重都成立。 */
    boss.x = BOSS_INITIAL_X; boss.y = BOSS_INITIAL_Y; boss.d = 0;
    fix_t tr, sr, sra;
    int bx, by;
    int idx1, idx2;
    int maxX = -999999, maxXY = 0;
    int vbgn, vbg[BATTERY_GROUP_MAX / 2], vn;
    cx = maxXY = vbgn = 0;

    RR_TRACE("[rr] cb: seed\n");
    foe_set_seed((unsigned long)seed);

    wx = 18000 + randN(round * 2000 + 5000);
    wy = 12000 + randN(round * 1500 + 3000);

    bn = round / 2 + 4 + randN(round / 2 + 2);
    for (; bn > 0 && bgn < BATTERY_GROUP_MAX / 2; bgni += 2) {
        bgn++;
        lbn = randN(3) + 1;
        if (lbn >= bn) {
            add_battery_group(&boss, bgni, bn);
            add_battery_group(&boss, bgni + 1, bn);
            break;
        }
        bn -= lbn;
        add_battery_group(&boss, bgni, lbn);
        add_battery_group(&boss, bgni + 1, lbn);
    }
    boss.batteryGroupNum = bgn * 2;
    RR_TRACE("[rr] cb: groups bgn=%d\n", bgn);

    cy = -wy;
    for (i = 0; i < bgn; i++) {
        cx = randN(wx * 2 / 3) + wx / 3;
        cy += wy * 3 / (bgn + 1);
        setBatteryGroupPos(&(boss.batteryGroup[i * 2]), &(boss.batteryGroup[i * 2 + 1]), cx, cy);
        if (cx > maxX) { maxX = cx; maxXY = cy; }
        if (i == 0) boss.collisionYUp = cy;
    }
    boss.collisionX[0] = -maxX * 4 / 3; boss.collisionY[0] = maxXY;
    boss.collisionX[4] = maxX * 4 / 3; boss.collisionY[4] = maxXY;
    boss.collisionX[1] = -cx * 4 / 3; boss.collisionY[1] = cy;
    boss.collisionX[3] = cx * 4 / 3; boss.collisionY[3] = cy;
    boss.collisionX[2] = 0; boss.collisionY[2] = cy / 2;
    if (boss.collisionYUp > maxXY - 10000) boss.collisionYUp = maxXY - 10000;

    boss.shield = BOSS_SHIELD + round * (BOSS_SHIELD_MAX - BOSS_SHIELD) / 4;
    boss.patternChangeShield = boss.shield * (70 + randN(8)) / 256;
    boss.damaged = boss.damageCnt = 0;
    bossDstBaseTime = (boss.shield / 40) * BOSS_TIMER_COUNT_UP;

    RR_TRACE("[rr] cb: shapes\n");
    setBatteryShape(&(boss.shape));
    for (i = 0; i < bgn; i++) {
        setBatteryShape(&(boss.batteryGroup[i * 2].shape));
        boss.batteryGroup[i * 2 + 1].shape = boss.batteryGroup[i * 2].shape;
    }

    RR_TRACE("[rr] cb: attacks\n");
    boss.patternNum = 4 + randN(3);
    for (j = 0; j < boss.patternNum; j++) {
        for (i = 0; i < bgn; i++) {
            setAttackIndex(&(boss.batteryGroup[i * 2].attack[j]), 0);
        }
    }
    for (j = 0; j < boss.patternNum; j++) {
        tr = rank;
        if (j == 0) {
            tr = bml_f_mul(tr, Qd(12, 10));
            vbgn = 1 + bgn / 2;
        } else {
            switch (randN(6)) {
            case 0: vbgn = 0; break;
            case 1: case 2: case 3: case 4: vbgn = 1; break;
            case 5: vbgn = 2; break;
            }
        }
        if (vbgn > bgn) vbgn = bgn;
        for (i = 0; i < bgn; i++) vbg[i] = 0;
        for (i = 0; i < vbgn; i++) {
            vn = randN(bgn);
            while (vbg[vn]) { vn--; if (vn < 0) vn += bgn; }
            vbg[vn] = 1;
        }
        sra = bml_f_div(tr, (fix_t)((fix_t)vbgn << FIX_SHIFT));
        for (i = 0; i < bgn; i++) {
            if (tr > 0 && vbg[i]) {
                int rnd = randN((int)(bml_f_to_int(sra * 256) + 1));
                sr = bml_f_div((fix_t)((fix_t)rnd << FIX_SHIFT), ((fix_t)256 << FIX_SHIFT)) + bml_f_div(sra, ((fix_t)2 << FIX_SHIFT));
                if (sr > tr) sr = tr;
                bn = boss.batteryGroup[i * 2].batteryNum;
                tr -= sr;
                sr = bml_f_div(sr, (fix_t)((fix_t)(bn * bn) << FIX_SHIFT));
                setAttackRank(&(boss.batteryGroup[i * 2].attack[j]), bml_f_div(sr, (fix_t)((fix_t)bn << FIX_SHIFT)));
                boss.batteryGroup[i * 2 + 1].attack[j] = boss.batteryGroup[i * 2].attack[j];
                boss.batteryGroup[i * 2 + 1].attack[j].xReverse *= -1;
                boss.batteryGroup[i * 2].limiter.max =
                    boss.batteryGroup[i * 2 + 1].limiter.max = (int)((double)rank / 281474976710656.0 * 5) + 1;
            } else {
                boss.batteryGroup[i * 2].attack[j].barrageType = NOT_EXIST_BARRAGE;
                boss.batteryGroup[i * 2 + 1].attack[j].barrageType = NOT_EXIST_BARRAGE;
            }
        }
        if (tr > 0) {
            setAttack(&(boss.topAttack[j]), tr, 1);
            boss.topLimiter.max = (int)((double)rank / 281474976710656.0 * 12) + 2;
        } else {
            boss.topAttack[j].barrageType = NOT_EXIST_BARRAGE;
        }
    }
    RR_TRACE("[rr] cb: pattern done\n");
    boss.patternLgt = 420 + randN(90);
    boss.patternIdx = 1;
    boss.patternCnt = BOSS_PATTERN_CHANGE_CNT;
    boss.state = CREATING;
    boss.stateCnt = BOSS_PATTERN_CHANGE_CNT;

    wx = 10000 - round * 2000 + randN(4001 - round * 1000);
    wy = 4500 - round * 800 + randN(2001 - round * 500);

    boss.mpNum = randN(3) + 2;
    for (i = 0; i < boss.mpNum / 2; i++) {
        boss.mpx[i * 2] = randN(wx / 2) + wx / 2;
        boss.mpx[i * 2 + 1] = -boss.mpx[i * 2];
        boss.mpy[i * 2] = boss.mpy[i * 2 + 1] = randN(wy * 2) - wy + boss.y;
    }
    if (boss.mpNum == 3) {
        boss.mpx[2] = 0;
        boss.mpy[2] = randN(wy * 2) - wy + boss.y;
    }
    for (i = 0; i < 8; i++) {
        idx1 = randN(boss.mpNum); idx2 = randN(boss.mpNum);
        if (idx1 == idx2) { idx2++; if (idx2 >= boss.mpNum) idx2 = 0; }
        bx = boss.mpx[idx1]; by = boss.mpy[idx2];
        boss.mpx[idx1] = boss.mpx[idx2];
        boss.mpy[idx1] = boss.mpy[idx2];
        boss.mpx[idx2] = bx; boss.mpy[idx2] = by;
    }
    boss.speed = randN(48) + 64 - 8 * round;
    boss.md = 2 + randN(3);
    boss.mpIdx = 0; boss.onRoute = 0;

    RR_TRACE("[rr] cb: trees\n");
    bossShape.r = 240; bossShape.g = 240; bossShape.b = 120;
    for (i = 0; i < boss.batteryGroupNum; i += 2) {
        BossTree* bg = &(bossShape.tree[i]);
        setBossTree(&(boss.batteryGroup[i]), &(bossShape.tree[i]), &(bossShape.tree[i + 1]));
        (void)bg;
    }
    RR_TRACE("[rr] cb: done\n");
    bossTimer = 0;
}

/* ---------------- 碰撞 / 伤害 / 碎片（boss.cc + foe.cc 的对应部分） ---------------- */
#define LIMITER_VANISH_CNT 8

int get_distance(int x, int y)
{
    if (x < 0) x = -x;
    if (y < 0) y = -y;
    if (x > y) return x + (y >> 1);
    return y + (x >> 1);
}

/* boss.cc: addBossTreeFrag —— 把一个树的骨架边与端点边炸成碎片 */
static void addBossTreeFrag(BossTree* bt)
{
    int i, dst, deg;
    int ox, oy;
    fix_t x, y;
    int bpn;
    x = Qd((int64_t)(boss.x * (float)FIELD_SCREEN_RATIO), FIELD_SCREEN_RATIO);
    y = -Qd((int64_t)(boss.y * (float)FIELD_SCREEN_RATIO), FIELD_SCREEN_RATIO);
    bpn = bt->posNum - 1;
    for (i = 0; i < bpn; i++) {
        ox = (int)((bt->x[i + 1] - bt->x[i]) >> 40);
        oy = -(int)((bt->y[i + 1] - bt->y[i]) >> 40);
        dst = get_distance(ox, oy);
        deg = get_deg(ox, oy);
        frag_add_boss(bml_f_div(bt->x[i + 1] + bt->x[i], ((fix_t)2 << FIX_SHIFT)) + x,
                      bml_f_div(-(bt->y[i + 1] + bt->y[i]), ((fix_t)2 << FIX_SHIFT)) + y,
                      bml_f_div(bt->z[i + 1] + bt->z[i], ((fix_t)2 << FIX_SHIFT)),
                      (fix_t)dst * (FIX_ONE / 512), deg);
    }
    for (i = 0; i < bt->epNum; i++) {
        ox = (int)((bt->ex[i] - bt->x[bpn]) >> 40);
        oy = -(int)((bt->ey[i] - bt->y[bpn]) >> 40);
        dst = get_distance(ox, oy);
        deg = get_deg(ox, oy);
        frag_add_boss(bml_f_div(bt->ex[i] + bt->x[bpn], ((fix_t)2 << FIX_SHIFT)) + x,
                      bml_f_div(-(bt->ey[i] + bt->y[bpn]), ((fix_t)2 << FIX_SHIFT)) + y,
                      bml_f_div(bt->ez[i] + bt->z[bpn], ((fix_t)2 << FIX_SHIFT)),
                      (fix_t)dst * (FIX_ONE / 512), deg);
    }
}

static void addBossTreeFragPart(void)
{
    addBossTreeFrag(&(bossShape.tree[randN(boss.batteryGroupNum)]));
}

/* foe.cc: clearFoeShape（子弹消失时按弹型炸出碎片） */
static void clearFoeShape(Foe* fe, int shape)
{
    fix_t x, y;
    int d;
    if (fe->spc == BATTERY) return;
    x = Qd(fe->x, FIELD_SCREEN_RATIO);
    y = -Qd(fe->y, FIELD_SCREEN_RATIO);
    d = (fe->d * fe->xReverse) & 1023;
    if (shape) {
        frag_add_shape(x, y, fe->morphBulletSize[fe->shapeType], d, fe->cnt,
                       fe->morphBulletShape[fe->shapeType], fe->mx, fe->my);
    } else {
        frag_add_shape(x, y, fe->morphBulletSize[fe->shapeType], d, fe->cnt,
                       -1, fe->mx, fe->my);
    }
}

static void clearFoesWithFrag(void)
{
    int i;
    for (i = 0; i < FOE_MAX; i++) {
        if (!foe_live_flag[i]) continue;
        clearFoeShape(&foes[i], 0);
        foe_remove_forced(&foes[i]);
    }
}

static void destroyBoss(void)
{
    boss.state = DESTROIED;
    boss.patternCnt = 999999;
    boss.stateCnt = BOSS_PATTERN_CHANGE_CNT * 2;
    clearFoesWithFrag();
    ship.absEng = 0;
}

/* 上一帧实际扣掉的血量（0=没打到）。板端主循环每步清零、步进后读一次，
   用来驱动震动反馈；放在这里而不是回调，是为了让 boss_sim 不依赖游戏中心。 */
int bossLastDamage;

void boss_damage(int dmg)
{
    if (g_perf_mode) return;   /* PERF element scene: keep the boss fight alive */
    /* Homing/reflected shots can arrive after a phase has ended. */
    if(dmg<=0||(boss.state!=ATTACKING&&boss.state!=LAST_ATTACK))return;
    if(dmg>boss.shield)dmg=boss.shield;
    bossLastDamage=dmg;
    int tn, pn, bn;
    int i, j;
    BossTree* bt;
    tn = randN(TREE_MAX_LENGTH);
    if (tn < boss.batteryGroupNum) {
        bt = &bossShape.tree[tn];
        pn = randN(bt->posNum);
        bt->wing[pn].size = bml_f_mul(bt->wing[pn].size, Qd(996,1000));
        bn = randN(boss.batteryGroup[tn].batteryNum);
        bt->eWing[bn].size = bml_f_mul(bt->eWing[bn].size, Qd(996,1000));
    }
    boss.shield -= dmg;
    boss.damaged = 1;
    switch (boss.state) {
    case ATTACKING:
        if (boss.shield <= boss.patternChangeShield) {
            boss.shield = boss.patternChangeShield;
            for (i = 0; i < boss.batteryGroupNum; i++) {
                BossTree* t = &bossShape.tree[i];
                for (j = 0; j < 4; j++) addBossTreeFrag(t);
                for (j = 0; j < t->posNum; j++) t->wing[j].size = 0;
                for (j = 0; j < boss.batteryGroup[i].batteryNum; j++) t->eWing[j].size = 0;
            }
            boss.state = CHANGE;
            boss.patternCnt = BOSS_PATTERN_CHANGE_CNT + 1;
            boss.stateCnt = BOSS_PATTERN_CHANGE_CNT;
            boss.patternIdx = 0;
            clearFoesWithFrag();
        }
        break;
    case LAST_ATTACK:
        if (boss.shield <= 0) {
            for (i = 0; i < boss.batteryGroupNum; i++) {
                BossTree* t = &bossShape.tree[i];
                for (j = 0; j < 2; j++) addBossTreeFrag(t);
            }
            destroyBoss();
        }
        break;
    }
}

void boss_damage_laser(int cnt)
{
    if (mode == NORMAL_MODE || mode == PSY_MODE) {
        boss_damage(40 - cnt);
    } else {
        boss_damage((40 - cnt) * 2 / 3);
    }
    bonusScore += (40 - cnt) / 8;
    if (bonusScore > 1000) bonusScore = 1000;
    ship.grzCnt++;
}

int boss_get_x(void) { return boss.x; }
int boss_get_y(void) { return boss.y; }

int boss_check_hit_downside(int x)
{
    int i;
    int x1, x2, y1, y2;
    if (boss.state != ATTACKING && boss.state != LAST_ATTACK) return -999999;
    for (i = 0; i < 4; i++) {
        x1 = boss.collisionX[i] + boss.x;
        x2 = boss.collisionX[i + 1] + boss.x;
        if (x1 <= x && x < x2) {
            y1 = boss.collisionY[i] + boss.y;
            y2 = boss.collisionY[i + 1] + boss.y;
            return (y2 - y1) * (x - x1) / (x2 - x1) + y1;
        }
    }
    return -999999;
}

int boss_check_hit_upside(void)
{
    return boss.y + boss.collisionYUp;
}

/* ---------------- moveBoss ---------------- */
static int handleLimiter(Limiter* lt, int allLmtOn_)
{
    if (!lt->on) {
        if (lt->cnt > lt->max) {
            lt->on = 1;
            lt->cnt /= 3; lt->cnt += 32;
        }
    }
    if ((boss.cnt & 3) == 0 && lt->cnt > 0) {
        lt->cnt--;
        if (allLmtOn_) lt->cnt -= 2;
        if (lt->on && lt->cnt <= 0) { lt->on = 0; lt->cnt = 0; }
    }
    return lt->on;
}

void moveBoss(void)
{
    int bpi;
    int i, j;
    int ax, ay, d, od, aod, emd;
    int dfsChg;
    int lmtOn;

    boss.patternCnt--;
    if (boss.patternCnt < 0) {
        if (boss.state == LAST_ATTACK) {
            boss.patternCnt = 999999;
        } else {
            boss.patternCnt = boss.patternLgt;
        }
        bpi = boss.patternIdx;
        boss.topLimiter.cnt = 0; boss.topLimiter.on = 0;
        setFoeBattery(&boss, &(boss.topBattery), &(boss.topAttack[bpi]), &(boss.shape),
                      &(boss.topLimiter), 0);
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BatteryGroup* bg = &(boss.batteryGroup[i]);
            bg->limiter.cnt = 0; bg->limiter.on = 0;
            for (j = 0; j < bg->batteryNum; j++) {
                setFoeBattery(&boss, &(bg->battery[j]), &(bg->attack[bpi]),
                              &(bg->shape), &(bg->limiter), j);
            }
        }
    } else if (boss.patternCnt == BOSS_PATTERN_CHANGE_CNT) {
        if (boss.topBattery.foe) foe_remove_forced(boss.topBattery.foe);
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BatteryGroup* bg = &(boss.batteryGroup[i]);
            for (j = 0; j < bg->batteryNum; j++) {
                if (bg->battery[j].foe) foe_remove_forced(bg->battery[j].foe);
            }
        }
    } else if (boss.patternCnt < BOSS_PATTERN_CHANGE_CNT) {
        if (boss.patternCnt <= BOSS_PATTERN_CHANGE_CNT / 2) {
            if (boss.patternCnt == BOSS_PATTERN_CHANGE_CNT / 2 && boss.state == ATTACKING) {
                boss.patternIdx++;
                if (boss.patternIdx >= boss.patternNum) boss.patternIdx = 1;
            }
            dfsChg = 6;
        } else {
            dfsChg = -6;
        }
        if (boss.topAttack[boss.patternIdx].barrageType != NOT_EXIST_BARRAGE) {
            bossShape.diffuse += dfsChg;
            if (bossShape.diffuse < 0) bossShape.diffuse = 0;
            else if (bossShape.diffuse > 255) bossShape.diffuse = 255;
        }
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BatteryGroup* bg = &(boss.batteryGroup[i]);
            if (bg->attack[boss.patternIdx].barrageType != NOT_EXIST_BARRAGE) {
                bossShape.tree[i].diffuse += dfsChg;
                if (bossShape.tree[i].diffuse < 0) bossShape.tree[i].diffuse = 0;
                else if (bossShape.tree[i].diffuse > 255) bossShape.tree[i].diffuse = 255;
            }
        }
    }

    if (boss.state >= DESTROIED_END) {
        boss.d = 0;
        boss.x += (BOSS_INITIAL_X - boss.x) >> 6;
        boss.y += (BOSS_INITIAL_Y - boss.y) >> 6;
    } else {
        ax = boss.mpx[boss.mpIdx];
        ay = boss.mpy[boss.mpIdx];
        d = get_deg(ax - boss.x, ay - boss.y);
        od = d - boss.d;
        if (od > 512) od -= 1024;
        if (od < -512) od += 1024;
        aod = absN(od);
        if (!boss.onRoute) {
            if (aod < 256) boss.onRoute = 1;
        } else {
            if (aod > 256) {
                boss.onRoute = 0;
                boss.mpIdx++; if (boss.mpIdx >= boss.mpNum) boss.mpIdx = 0;
            }
        }
        emd = boss.md;
        if (aod < emd) boss.d = d;
        else if (od > 0) boss.d += emd;
        else boss.d -= emd;
        boss.d &= 1023;
        boss.x += (sctbl_shared(boss.d) * boss.speed) >> 8;
        boss.y -= (sctbl_shared(boss.d + 256) * boss.speed) >> 8;
    }
    if (boss.y < -FIELD_HEIGHT_8 / 2) boss.y = -FIELD_HEIGHT_8 / 2;

    lmtOn = 1;
    if (boss.topBattery.foe) {
        boss.topBattery.foe->x = boss.x;
        boss.topBattery.foe->y = boss.y;
    }
    if (boss.topAttack[boss.patternIdx].barrageType != NOT_EXIST_BARRAGE) {
        lmtOn &= handleLimiter(&(boss.topLimiter), allLmtOn);
    }
    for (i = 0; i < boss.batteryGroupNum; i++) {
        BatteryGroup* bg = &(boss.batteryGroup[i]);
        if (bg->attack[boss.patternIdx].barrageType != NOT_EXIST_BARRAGE) {
            lmtOn &= handleLimiter(&(bg->limiter), allLmtOn);
        }
        for (j = 0; j < bg->batteryNum; j++) {
            Battery* bt = &(bg->battery[j]);
            if (bt->foe) {
                bt->foe->x = boss.x + bt->x;
                bt->foe->y = boss.y + bt->y;
            }
        }
    }
    allLmtOn = lmtOn ? 1 : 0;

    boss.r = bossShape.r; boss.g = bossShape.g; boss.b = bossShape.b;
    if (boss.damaged) {
        if ((boss.damageCnt & 1) == 0) {
            boss.r = bossShape.r / 2; boss.g = 255; boss.b = bossShape.b / 2;
        }
        boss.damageCnt++;
        if (mode == NORMAL_MODE) {
            /* addScore：本 driver 不计分 */
        }
    } else {
        if (boss.damageCnt > 0) boss.damageCnt = 0;
    }
    boss.damaged = 0;
    boss.cnt++;

    boss.stateCnt--;
    switch (boss.state) {
    case CREATING:
        if (boss.stateCnt <= 0) boss.state = ATTACKING;
        break;
    case CHANGE:
        if (boss.stateCnt <= 0) boss.state = LAST_ATTACK;
        break;
    case DESTROIED:
        if (randN(7) == 0) addBossTreeFragPart();
        if (randN(15) == 0) { /* playChunk(6) */ }
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BossTree* bt = &bossShape.tree[i];
            for (j = 0; j < bt->posNum; j++)
                bt->wing[j].size = bml_f_mul(bt->wing[j].size, Qd(99,100));
            for (j = 0; j < boss.batteryGroup[i].batteryNum; j++)
                bt->eWing[j].size = bml_f_mul(bt->eWing[j].size, Qd(985,1000));
        }
        if (boss.stateCnt <= 0) {
            int bs;
            for (i = 0; i < boss.batteryGroupNum; i++) {
                BossTree* t = &bossShape.tree[i];
                for (j = 0; j < 16; j++) addBossTreeFrag(t);
            }
            boss.stateCnt = 999999;
            boss.state = DESTROIED_END;
            bs = (long)(bossDstBaseTime * 3 - bossTimer) * 5000 / (bossDstBaseTime * 2);
            if (bs < 0 || bossTimer >= BOSS_TIME_UP) bs = 0;
            bs *= 100;
            (void)bs;   /* initBossScoreAtr：结算分数，暂未接入渲染 */
        }
        break;
    case DESTROIED_END:
        break;
    }
    if (boss.state == ATTACKING || boss.state == LAST_ATTACK) {
        bossTimer += BOSS_TIMER_COUNT_UP;
        if (bossTimer >= BOSS_TIME_UP) {
            bossTimer = BOSS_TIME_UP;
            destroyBoss();
        }
    }

    /* drawBoss 的副作用（boss.cc: drawBoss 在 CREATING/CHANGE 时给 wing/eWing 赋 size）。
     * 原版是在渲染时赋值，但那会喂给下一帧的 DESTROIED 衰减（wing[j].size *= 0.99），
     * 所以必须作为**状态**在每帧更新 —— 否则翼板永远是 0（初始值），boss 只有骨架。
     * 关键点：只有 `crBpn == bpn`（最后一段已长成）时才赋值；ATTACKING 之后冻结在
     * 最后一帧的值，实测为 crBpl/255 = 255/255 = 1.0。 */
    if (boss.state == CREATING || boss.state == CHANGE) {
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BossTree* bt = &bossShape.tree[i];
            int bpn = bt->posNum - 1;
            int crBpn = (bpn + 1) * (BOSS_PATTERN_CHANGE_CNT - boss.stateCnt - 1)
                        / BOSS_PATTERN_CHANGE_CNT;
            int per = BOSS_PATTERN_CHANGE_CNT / (bpn + 1);
            int crBpl = per ? 255 - (boss.stateCnt % per * 256) / per : 0;
            if (crBpn == bpn) {
                fix_t div = (boss.state == CREATING) ? ((fix_t)255 << FIX_SHIFT) : ((fix_t)128 << FIX_SHIFT);
                fix_t sz = bml_f_div((fix_t)((fix_t)crBpl << FIX_SHIFT), div);
                for (j = 0; j < bt->posNum; j++) bt->wing[j].size = sz;
                for (j = 0; j < bt->epNum; j++) bt->eWing[j].size = sz;
            }
        }
    }
}

/* ---------------- 输出 ---------------- */
void dump_shape(void)
{
    int i, j, k;
    printf("C %d\n", boss.batteryGroupNum);
    for (i = 0; i < boss.batteryGroupNum; i++) {
        BossTree* bt = &bossShape.tree[i];
        printf("E %d %d", i, bt->epNum);
        for (j = 0; j < bt->epNum; j++)
            printf(" %.17g %.17g", (double)bt->ex[j] / 281474976710656.0,
                   (double)bt->ey[j] / 281474976710656.0);
        printf("\n");
        printf("N %d %d", i, bt->posNum);
        for (j = 0; j < bt->posNum; j++)
            printf(" %.17g %.17g %.17g",
                   (double)bt->x[j] / 281474976710656.0,
                   (double)bt->y[j] / 281474976710656.0,
                   (double)bt->z[j] / 281474976710656.0);
        printf("\n");
        for (j = 0; j < bt->posNum; j++) {
            for (k = 0; k < bt->wing[j].wingNum; k++) {
                printf("W %d %d %d %.17g %.17g %.17g %.17g %.17g %.17g\n", i, j, k,
                       (double)bt->wing[j].x[k][0] / 281474976710656.0,
                       (double)bt->wing[j].y[k][0] / 281474976710656.0,
                       (double)bt->wing[j].z[k][0] / 281474976710656.0,
                       (double)bt->wing[j].x[k][1] / 281474976710656.0,
                       (double)bt->wing[j].y[k][1] / 281474976710656.0,
                       (double)bt->wing[j].z[k][1] / 281474976710656.0);
            }
        }
        for (j = 0; j < bt->epNum; j++) {
            for (k = 0; k < bt->eWing[j].wingNum; k++) {
                printf("K %d %d %d %.17g %.17g %.17g %.17g %.17g %.17g\n", i, j, k,
                       (double)bt->eWing[j].x[k][0] / 281474976710656.0,
                       (double)bt->eWing[j].y[k][0] / 281474976710656.0,
                       (double)bt->eWing[j].z[k][0] / 281474976710656.0,
                       (double)bt->eWing[j].x[k][1] / 281474976710656.0,
                       (double)bt->eWing[j].y[k][1] / 281474976710656.0,
                       (double)bt->eWing[j].z[k][1] / 281474976710656.0);
            }
        }
    }
}

#ifndef BOSS_SIM_NO_MAIN
int main(int argc, char** argv)
{
    int frames, round_, seed, i, tick, j;
    fix_t rank;
    int kill_at = -1;
    int frames_arg = 0;

    if (argc < 5) {
        fprintf(stderr, "usage: %s <barrage_root> <round> <rank> <frames> [seed] [kill_at]\n", argv[0]);
        return 2;
    }
    {
        const char* root = argv[1];
        char path[512];
        int b;
        round_ = atoi(argv[2]);
        rank = Qd((int64_t)(atof(argv[3]) * 10000.0), 10000);
        frames = atoi(argv[4]);
        frames_arg = frames;
        seed = (argc > 5) ? atoi(argv[5]) : 1;
        if (argc > 6) kill_at = atoi(argv[6]);
        if (argc > 7) mode = atoi(argv[7]);   /* 0=NORMAL 1=PSY 2=IKA 3=GW */
        if (mode < 0 || mode > 3) mode = NORMAL_MODE;

        char manifest[512];
        FILE* mf;
        snprintf(manifest, sizeof(manifest), "%s/manifest.txt", root);
        mf = fopen(manifest, "r");
        if (!mf) {
            fprintf(stderr, "missing %s\n", manifest);
            return 3;
        }
        for (b = 0; b < 6; b++) {
            int k = 0;
            char line[512];
            rewind(mf);
            while (fgets(line, sizeof(line), mf)) {
                char dmode[64], nm[256];
                int idx;
                if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
                if (sscanf(line, "%63s %d %255s", dmode, &idx, nm) != 3) continue;
                if (strcmp(dmode, BARRAGE_DIR_NAME[b]) != 0) continue;
                if (k >= 64) break;
                snprintf(path, sizeof(path), "%s/%s/%s", root, BARRAGE_DIR_NAME[b], nm);
                {
                    size_t L = strlen(path);
                    if (L > 4 && strcmp(path + L - 4, ".xml") == 0) strcpy(path + L - 4, ".bml");
                }
                g_barrage_idx[b][k] = foe_load_barrage(path);
                if (g_barrage_idx[b][k] < 0) {
                    fprintf(stderr, "cannot load %s\n", path);
                    return 3;
                }
                k++;
            }
            g_barrage_num[b] = k;
        }
        fclose(mf);
    }

    if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] barrages loaded");
    foe_init_tables();
    foe_init();
    frag_init();
    player_init(mode);
    if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] tables+foes ready");
    baseSize[0] = Qd(4, 10); baseSize[1] = Qd(36, 100); baseSize[2] = Qd(3, 10);

    boss.x = BOSS_INITIAL_X; boss.y = BOSS_INITIAL_Y;
    boss.d = 0;
    boss.cnt = 0;
    if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] createBoss...");
    createBoss(seed, rank, round_);
    if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] createBoss done: bgNum=%d patternNum=%d", boss.batteryGroupNum, boss.patternNum);
    if (mode == NORMAL_MODE || mode == PSY_MODE || mode == IKA_MODE || mode == GW_MODE) { /* keep */ }

    printf("H %d %.17g %d %d %d\n", mode, (double)rank / 281474976710656.0,
           round_, seed, frames_arg);
    dump_shape();

    for (tick = 0; tick < frames; tick++) {
        int nf;
        if (tick == kill_at) {
            boss.state = DESTROIED;
            boss.patternCnt = 999999;
            boss.stateCnt = BOSS_PATTERN_CHANGE_CNT * 2;
        }
        if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] tick %d moveBoss", tick);
        player_move(1);              /* rr.c: moveShip（含 addLaser，仿真里常按射击） */
        moveBoss();
        player_move_lasers();
        nf = foe_move_all(tick);
        frag_move();
        if (getenv("BOSS_DEBUG")) fprintf(stderr, "[dbg] tick %d done nf=%d", tick, nf);
        printf("T %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
               tick, nf, boss.state, boss.x, boss.y, boss.d, boss.shield, boss.cnt,
               boss.r, boss.g, boss.b, boss.stateCnt, boss.patternIdx, boss.patternCnt,
               bossShape.diffuse);
        printf("P %d %d %.9g %d %d %d %d\n",
               ship.x, ship.y, (double)player_ship_deg(), ship.invCnt,
               ship.laserCnt, ship.bombCnt, laserWidth);
        for (i = 0; i < LASER_MAX; i++) {
            if (lasers[i].cnt == NOT_EXIST) continue;
            printf("L %d %d %d %d %d\n", ship.x, ship.y + lasers[i].y,
                   lasers[i].color, lasers[i].cnt,
                   lasers[i].cnt > 1 ? 1 : (lasers[i].cnt == 1 ? 0 : 2));
        }
        {
            int fi;
            const Frag* fp = frag_pool();
            for (fi = 0; fi < FRAG_MAX; fi++) {
                if (fp[fi].cnt <= 0) continue;
                printf("F %.9g %.9g %.9g %.9g %d %d %d %d %d\n",
                       (double)fp[fi].x / 281474976710656.0,
                       (double)fp[fi].y / 281474976710656.0,
                       (double)fp[fi].z / 281474976710656.0,
                       (double)fp[fi].width / 281474976710656.0,
                       fp[fi].d1, fp[fi].d2,
                       fp[fi].r[fp[fi].cnt & (FRAG_COLOR_NUM - 1)],
                       fp[fi].g[fp[fi].cnt & (FRAG_COLOR_NUM - 1)],
                       fp[fi].b[fp[fi].cnt & (FRAG_COLOR_NUM - 1)]);
            }
        }
        for (i = 0; i < FOE_MAX; i++) {
            Foe* fe = &foes[i];
            if (!foe_live_flag[i]) continue;
            /* foe.cc drawBullets: d 用的是**实际位移方向**（不是 fe->d 指令方向），
             * (0,0) 时 getDeg 返回 512；drawShape 内部再按弹型决定用 d 还是 cnt 自旋。 */
            printf("B %d %d %d %d %d %d %.17g %d\n",
                   fe->x, fe->y, 1023 - get_deg(fe->x - fe->px, fe->y - fe->py),
                   fe->shapeType,
                   fe->morphBulletShape[fe->shapeType], fe->color,
                   (double)fe->morphBulletSize[fe->shapeType] / 281474976710656.0,
                   fe->cnt);
        }
        for (j = 0; j < boss.batteryGroupNum; j++) {
            BossTree* bt = &bossShape.tree[j];
            for (i = 0; i < bt->posNum; i++)
                printf("Z %d %d %.17g\n", j, i, (double)bt->wing[i].size / 281474976710656.0);
            for (i = 0; i < bt->epNum; i++)
                printf("Y %d %d %.17g\n", j, i, (double)bt->eWing[i].size / 281474976710656.0);
            printf("D %d %d\n", j, bt->diffuse);
        }
    }
    return 0;
}
#endif /* BOSS_SIM_NO_MAIN */
