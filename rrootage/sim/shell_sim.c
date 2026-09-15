/* shell_sim.c — 游戏壳（rr.c 的 TITLE / IN_GAME / STAGE_CLEAR / GAMEOVER 流程）。
 *
 * 复用 boss_sim.c 的全部战斗逻辑（通过 BOSS_SIM_NO_MAIN 把它当库 include），
 * 只补上：
 *   - initStageState：40 关 x 4 模式的 rank / seed（attractmanager.c 的公式）
 *   - 标题菜单：45 格网格（4 MODE + 40 STAGE + QUIT）的坐标与高亮
 *   - 结算：STAGE_CLEAR / GAMEOVER，以及回标题
 * 不做：键盘交互（用命令行 --select 指定选中的格子）、hi-score 存盘、演示模式录制。
 *
 * 输出（在 boss_sim 的 H/C/T/B/Z/Y/P/L/F 之外）：
 *   S <status> <slcStg> <mode> <stage> <score> <hiScore> <titleCnt> <clearMask...>
 *     status: 0=TITLE 1=IN_GAME 2=GAMEOVER 3=STAGE_CLEAR
 *     slcStg: 当前选中的菜单格（-4..-1 = 模式, 0..39 = 关卡, 40 = QUIT）
 *     clearMask: 10 个十六进制位（每 4 关一组的 clear 状态）
 */
#define BOSS_SIM_NO_MAIN
#include "boss_sim.c"

#define STAGE_NUM 40
#define SAME_RANK_STAGE_NUM 4
#define MODE_NUM 4
#define QUIT_STAGE_NUM (STAGE_NUM + 1)
#define STG_BOX_NUM (STAGE_NUM + MODE_NUM + 1)
#define STG_BOX_SIZE 21
#define RANK_UP_BASE 1.25f

#define ST_TITLE 0
#define ST_INGAME 1
#define ST_GAMEOVER 2
#define ST_CLEAR 3

static int status_ = ST_TITLE;
static int slcStg = 0;
static int scene = -1;
static fix_t stageRank;
static int stageSeed;
static int titleCnt = 0;
static long score = 0;
static int clearFlg[STAGE_NUM];      /* 简化的 hi-score clear 表 */
static int gameOverCnt = 0;
static int stageX[STG_BOX_NUM], stageY[STG_BOX_NUM];

/* attractmanager.c: initAttractManager 的网格布局 */
static void init_menu_layout(void)
{
    int i, j, x, y, s = 0;
    y = 172;
    for (i = 0; i < 12; i++, y += STG_BOX_SIZE * 1.2f) {
        x = 180;
        if (i < 11) {
            for (j = 0; j < SAME_RANK_STAGE_NUM; j++, s++, x += STG_BOX_SIZE * 1.2f) {
                stageX[s] = x; stageY[s] = y;
            }
        } else {
            stageX[s] = x; stageY[s] = y;
        }
    }
}

/* attractmanager.c: initStageState —— 40 关的 rank 与 seed */
static void init_stage_state(int stg)
{
    float rb;
    int rn, sn, i;
    scene = -1;
    rn = stg / SAME_RANK_STAGE_NUM;
    sn = stg % SAME_RANK_STAGE_NUM;
    if (sn == SAME_RANK_STAGE_NUM - 1) {
        stageSeed = (int)(nextRand() & 0x7fffffff);
    } else {
        stageSeed = stg * 10357 + 5449 + mode * 947;
    }
    {
        float rank = 0.1f;
        rb = 0;
        for (i = 0; i < rn; i++) {
            rb += RANK_UP_BASE;
            rank += rb;
        }
        if (stg >= STAGE_NUM || stg < 0) rank = 0;
        stageRank = Q(rank);
    }
}

static void start_stage(int stg)
{
    init_stage_state(stg);
    foe_init();
    frag_init();
    player_init(mode);
    boss.x = BOSS_INITIAL_X; boss.y = BOSS_INITIAL_Y;
    boss.d = 0; boss.cnt = 0;
    bossTimer = 0;
    createBoss(stageSeed, stageRank, stg / SAME_RANK_STAGE_NUM);
    /* boss 已生成：输出树/翼/端点（播放器渲染 boss 体要用）。只输出一次 ——
     * 后面的重开会重新 createBoss，形状数据会变，播放器只认第一份。 */
    {
        static int shape_dumped = 0;
        if (!shape_dumped) { dump_shape(); shape_dumped = 1; }
    }
    status_ = ST_INGAME;
    gameOverCnt = 0;
    printf("S %d %d %d %d %ld %d %d", status_, slcStg, mode, stg, score, 0, titleCnt);
    {
        int k;
        for (k = 0; k < 10; k++) {
            int c = 0;
            for (int q = 0; q < SAME_RANK_STAGE_NUM; q++)
                if (clearFlg[k * SAME_RANK_STAGE_NUM + q]) c |= 1 << q;
            printf(" %x", c);
        }
    }
    printf("\n");
    printf("R %d %d %d %.17g\n", stg, mode, stageSeed, (double)stageRank / 281474976710656.0);
}

int main(int argc, char** argv)
{
    int frames, i, tick;
    const char* root;
    int startStage = 0;
    int showcase = 0;      /* 标题画面的演示：也让 boss 跑起来 */
    char path[512];
    FILE* mf;
    int b;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <barrage_root> <frames> [start_stage] [mode] [select]\n", argv[0]);
        return 2;
    }
    root = argv[1];
    frames = atoi(argv[2]);
    if (argc > 3) startStage = atoi(argv[3]);
    if (argc > 4) mode = atoi(argv[4]);
    if (argc > 5) slcStg = atoi(argv[5]);
    if (mode < 0 || mode > 3) mode = NORMAL_MODE;

    snprintf(path, sizeof(path), "%s/manifest.txt", root);
    mf = fopen(path, "r");
    if (!mf) { fprintf(stderr, "missing %s\n", path); return 3; }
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
            if (g_barrage_idx[b][k] < 0) { fprintf(stderr, "cannot load %s\n", path); return 3; }
            k++;
        }
        g_barrage_num[b] = k;
    }
    fclose(mf);

    foe_init_tables();
    init_menu_layout();
    {
        double bs[3] = { 0.4, 0.36, 0.3 };
        for (i = 0; i < 3; i++) baseSize[i] = Q(bs[i]);
    }
    printf("H %d %.17g %d %d %d\n", mode, 0.0, startStage, 0, frames);
    dump_shape();      /* 标题阶段还没有 boss，先出一次占位（全 0） */

    /* 标题 60 帧 → 进关 */
    for (tick = 0; tick < frames; tick++) {
        int nf;
        if (status_ == ST_TITLE) {
            titleCnt++;
            if (titleCnt >= 60) { start_stage(startStage); titleCnt = 0; continue; }
            printf("S %d %d %d %d %ld %d %d\n", status_, slcStg, mode, startStage, score, 0, titleCnt);
            printf("T %d 0 %d 0 0 0 0 0 0 0 0 0 0 0\n", tick, boss.state);
            continue;
        }
        player_move(1);
        moveBoss();
        player_move_lasers();
        nf = foe_move_all(tick);
        frag_move();
        /* 简易胜负判定：boss 被摧毁 → STAGE_CLEAR；自机无敌耗尽且被撞 → GAMEOVER（未实现碰撞，
         * 这里用计时兜底让流程能闭环） */
        if (boss.state == DESTROIED_END || boss.state == DESTROIED) {
            if (status_ == ST_INGAME) {
                status_ = ST_CLEAR;
                gameOverCnt = 0;
                scene = 0;
                if (startStage >= 0 && startStage < STAGE_NUM) clearFlg[startStage] = 1;
                score += 10000;
            }
        }
        if (status_ == ST_CLEAR || status_ == ST_GAMEOVER) {
            gameOverCnt++;
            if (gameOverCnt > 120) { status_ = ST_TITLE; titleCnt = 0; }
        }
        printf("S %d %d %d %d %ld %d %d", status_, slcStg, mode, startStage, score, 0, titleCnt);
        for (i = 0; i < 10; i++) {
            int c = 0, q;
            for (q = 0; q < SAME_RANK_STAGE_NUM; q++)
                if (clearFlg[i * SAME_RANK_STAGE_NUM + q]) c |= 1 << q;
            printf(" %x", c);
        }
        printf("\n");
        printf("T %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d\n",
               tick, nf, boss.state, boss.x, boss.y, boss.d, boss.shield, boss.cnt,
               boss.r, boss.g, boss.b, boss.stateCnt, boss.patternIdx, boss.patternCnt,
               bossShape.diffuse);
        printf("P %d %d %.9g %d %d %d %d\n", ship.x, ship.y, (double)player_ship_deg(),
               ship.invCnt, ship.laserCnt, ship.bombCnt, laserWidth);
        for (i = 0; i < LASER_MAX; i++) {
            if (lasers[i].cnt == NOT_EXIST) continue;
            printf("L %d %d %d %d %d\n", ship.x, ship.y + lasers[i].y, lasers[i].color,
                   lasers[i].cnt, lasers[i].cnt > 1 ? 1 : (lasers[i].cnt == 1 ? 0 : 2));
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
            if (fe->spc == NOT_EXIST) continue;
            printf("B %d %d %d %d %d %d %.17g %d\n",
                   fe->x, fe->y, 1023 - get_deg(fe->x - fe->px, fe->y - fe->py),
                   fe->shapeType, fe->morphBulletShape[fe->shapeType], fe->color,
                   (double)fe->morphBulletSize[fe->shapeType] / 281474976710656.0, fe->cnt);
        }
        for (i = 0; i < boss.batteryGroupNum; i++) {
            BossTree* bt = &bossShape.tree[i];
            int j;
            for (j = 0; j < bt->posNum; j++)
                printf("Z %d %d %.17g\n", i, j, (double)bt->wing[j].size / 281474976710656.0);
            for (j = 0; j < bt->epNum; j++)
                printf("Y %d %d %.17g\n", i, j, (double)bt->eWing[j].size / 281474976710656.0);
            printf("D %d %d\n", i, bt->diffuse);
        }
        (void)showcase;
    }
    return 0;
}
