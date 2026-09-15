/* fix_driver.c — 定点（Q16.48）弹幕 driver，与 ref_driver.cpp 逐帧对拍。
 *
 * 用法：fix_driver.exe <file.bml> <rank> <frames> [aim] [seed] [initd] [initspd]
 * 输出格式与 ref_driver.exe 完全一致（H/T/B 行），可直接 diff。
 *
 * 单 battery、无 boss、无 morph —— 目的就是把 BulletML 求值器本身
 * （bml_vm.c）夹在完全相同的游戏侧逻辑里对拍。完整 boss 场景见 boss_sim.c。
 * 游戏侧逻辑在 foe_sim.c（与 boss_sim 共用）。
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "foe_sim.h"

/* foe_sim.c 现在会读 mode（IKA 弹色收敛）；这个单 battery 对拍 driver 永远按 NORMAL 跑 */
int mode = 0;   /* NORMAL_MODE */

int main(int argc, char** argv)
{
    int frames, initd, initspd, i, tick, bidx;
    unsigned int seed;
    fix_t rank;
    const char* base;
    Limiter lim;
    int bshape[BULLET_TYPE_NUM];
    fix_t bsize[BULLET_TYPE_NUM];

    if (argc < 4) {
        fprintf(stderr, "usage: %s <file.bml> <rank> <frames> [aim] [seed] [initd] [initspd]\n", argv[0]);
        return 2;
    }
    rank = (fix_t)(atof(argv[2]) * 281474976710656.0);      /* 2^48 */
    frames = atoi(argv[3]);
    if (argc > 4) g_aim_fix = (fix_t)(atof(argv[4]) * 281474976710656.0);
    seed = (argc > 5) ? (unsigned int)atoi(argv[5]) : 1u;
    initd = (argc > 6) ? atoi(argv[6]) : 512;
    initspd = (argc > 7) ? atoi(argv[7]) : 0;

    bidx = foe_load_barrage(argv[1]);
    if (bidx < 0) { fprintf(stderr, "cannot load %s\n", argv[1]); return 2; }

    foe_init_tables();
    foe_init();
    foe_srand_msvc(seed);

    memset(&lim, 0, sizeof(lim));
    for (i = 0; i < BULLET_TYPE_NUM; i++) {
        bshape[i] = 0;
        bsize[i] = FIX_ONE;
    }
    if (!foe_add_battery(0, 0, rank, initd, initspd, 1,
                         NULL, 0, 0, FIX_ONE, FIX_ONE,
                         0, bshape, bsize, &lim, 0, bidx)) {
        fprintf(stderr, "no foe slot\n");
        return 3;
    }

    base = strrchr(argv[1], '/');
    if (!base) base = strrchr(argv[1], '\\');
    base = base ? base + 1 : argv[1];
    {
        char namebuf[256];
        size_t L;
        snprintf(namebuf, sizeof(namebuf), "%s", base);
        L = strlen(namebuf);
        if (L > 4 && strcmp(namebuf + L - 4, ".bml") == 0) strcpy(namebuf + L - 4, ".xml");
        printf("H %s rank=%.17g frames=%d aim=%.17g seed=%u initd=%d initspd=%d\n",
               namebuf, (double)rank / 281474976710656.0, frames,
               (double)g_aim_fix / 281474976710656.0, seed, initd, initspd);
    }

    for (tick = 0; tick < frames; tick++) {
        int nf = foe_move_all(tick);
        printf("T %d %d\n", tick, nf);
        for (i = 0; i < FOE_MAX; i++) {
            Foe* fe = &foes[i];
            if (fe->spc == NOT_EXIST) continue;
            printf("B %d %d %d %d %d %d %d %d\n",
                   i, fe->spc, fe->x, fe->y, fe->d, fe->spd, fe->cnt, fe->shapeType);
        }
    }
    return 0;
}
