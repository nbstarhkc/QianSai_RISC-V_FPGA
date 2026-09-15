# -*- coding: utf-8 -*-
"""boss 渲染几何做 float 镜像（渲染循环里零 int64→float 转换）。

依据（板端实测）：
  - boss 渲染段 6.6-8.0 ms/帧；同段重画一遍只快 2% ⇒ 不是 cache
  - 微基准 d2_square 每调用 ~185 周期×10（单位换算错了）⇒ 实际 ~1850 周期
  - draw_wing_engine 每个翼调用 6 次 __floatdisf（(float)int64）+ double 参数
    (__ledf2/__truncdfsf2) ⇒ 开销在软浮点转换上

做法：在 BossTree 里增加 float 镜像数组（建 boss 时填一次），渲染只读 float。
不动任何游戏逻辑（原 fix_t 数组照原样保留、照原样更新）。
"""
import io

NL = chr(10)
P = 'sim/boss_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def rep(old, new, label):
    global s
    o, n = old.replace(NL, CR), new.replace(NL, CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 1) BossWing 加 float 镜像
rep(NL.join([
 'typedef struct {',
 '    fix_t x[BOSS_WING_MAX][2], y[BOSS_WING_MAX][2], z[BOSS_WING_MAX][2];',
 '    int wingNum;',
 '    fix_t size;',
 '} BossWing;']),
 NL.join([
 'typedef struct {',
 '    fix_t x[BOSS_WING_MAX][2], y[BOSS_WING_MAX][2], z[BOSS_WING_MAX][2];',
 '    /* float 镜像：板端 (float)int64 是 libgcc 的 __floatdisf（软件、上百周期），',
 '     * 渲染每帧要转几百次 —— 几何静态，建 boss 时转一次存这里。 */',
 '    float fx[BOSS_WING_MAX][2], fy[BOSS_WING_MAX][2], fz[BOSS_WING_MAX][2];',
 '    int wingNum;',
 '    fix_t size;',
 '} BossWing;']),
 'BossWing float 镜像')

# 2) BossTree 加 float 镜像
rep(NL.join([
 'typedef struct {',
 '    fix_t x[TREE_MAX_LENGTH], y[TREE_MAX_LENGTH], z[TREE_MAX_LENGTH];',
 '    fix_t ex[BATTERY_MAX], ey[BATTERY_MAX], ez[BATTERY_MAX];',
 '    BossWing wing[TREE_MAX_LENGTH], eWing[BATTERY_MAX];',
 '    int posNum, epNum;',
 '    int diffuse;',
 '} BossTree;']),
 NL.join([
 'typedef struct {',
 '    fix_t x[TREE_MAX_LENGTH], y[TREE_MAX_LENGTH], z[TREE_MAX_LENGTH];',
 '    fix_t ex[BATTERY_MAX], ey[BATTERY_MAX], ez[BATTERY_MAX];',
 '    /* float 镜像（见 BossWing 的注释）：[0..2] = x,y,z */',
 '    float fp[TREE_MAX_LENGTH][3];',
 '    float fex[BATTERY_MAX][3];',
 '    BossWing wing[TREE_MAX_LENGTH], eWing[BATTERY_MAX];',
 '    int posNum, epNum;',
 '    int diffuse;',
 '} BossTree;']),
 'BossTree float 镜像')

# 3) setBossWing 里填 wing 镜像
rep(NL.join([
 '            rw->x[i][j] = -lw->x[i][j];',
 '            rw->y[i][j] = lw->y[i][j];',
 '            rw->z[i][j] = lw->z[i][j];']),
 NL.join([
 '            rw->x[i][j] = -lw->x[i][j];',
 '            rw->y[i][j] = lw->y[i][j];',
 '            rw->z[i][j] = lw->z[i][j];',
 '            lw->fx[i][j] =  (float)lw->x[i][j] * (1.0f / 281474976710656.0f);',
 '            lw->fy[i][j] =  (float)lw->y[i][j] * (1.0f / 281474976710656.0f);',
 '            lw->fz[i][j] =  (float)lw->z[i][j] * (1.0f / 281474976710656.0f);',
 '            rw->fx[i][j] = -lw->fx[i][j];',
 '            rw->fy[i][j] =  lw->fy[i][j];',
 '            rw->fz[i][j] =  lw->fz[i][j];']),
 'setBossWing 填镜像')

# 4) setBossTree 里填点/端点镜像
rep(NL.join([
 '        x += cx; y += cy;',
 '        setBossWing(&(left->wing[i]), &(right->wing[i]), 10000, 2);',
 '    }',
 '}']),
 NL.join([
 '        x += cx; y += cy;',
 '        setBossWing(&(left->wing[i]), &(right->wing[i]), 10000, 2);',
 '    }',
 '    {   /* float 镜像：骨架点与端点（渲染只读这些）*/',
 '        int m;',
 '        for (m = 0; m <= tn && m < TREE_MAX_LENGTH; m++) {',
 '            left->fp[m][0]  =  (float)left->x[m]  * (1.0f / 281474976710656.0f);',
 '            left->fp[m][1]  =  (float)left->y[m]  * (1.0f / 281474976710656.0f);',
 '            left->fp[m][2]  =  (float)left->z[m]  * (1.0f / 281474976710656.0f);',
 '            right->fp[m][0] = -left->fp[m][0];',
 '            right->fp[m][1] =  left->fp[m][1];',
 '            right->fp[m][2] =  left->fp[m][2];',
 '        }',
 '        for (m = 0; m < bn; m++) {',
 '            left->fex[m][0]  =  (float)left->ex[m]  * (1.0f / 281474976710656.0f);',
 '            left->fex[m][1]  =  (float)left->ey[m]  * (1.0f / 281474976710656.0f);',
 '            left->fex[m][2]  =  (float)left->ez[m]  * (1.0f / 281474976710656.0f);',
 '            right->fex[m][0] = -left->fex[m][0];',
 '            right->fex[m][1] =  left->fex[m][1];',
 '            right->fex[m][2] =  left->fex[m][2];',
 '        }',
 '    }',
 '}']),
 'setBossTree 填镜像')

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
