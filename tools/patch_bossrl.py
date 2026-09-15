# -*- coding: utf-8 -*-
"""boss 渲染几何做 float 镜像：渲染循环里零 int64→float 转换（板端 __floatdisf 很贵）。

实测依据（板端）：
  boss 渲染段 6.6-8.0 ms/帧（rdcycle/CLINT 两种口径），但同样这段代码重画一遍只快 2%
  ⇒ 不是 cache；微基准里 d2_square 每调用 ~1850 周期（2 个三角）而纯几何最多几百周期
  ⇒ 开销在 QD() = (float)int64 → __floatdisf 软件转换（每翼 7 次），
     加上 draw_wing_engine 的 `double sz` 参数（__ledf2/__truncdfsf2）。

做法：createBoss 里（setBossTree 之后）把 bt->x/y/z、ex/ey/ez、wing/eWing 偏移一次性
转成 float 存进 g_brl[]；渲染循环只读 float，和原式逐项对应（含 y 的符号）。
wing/eWing 的 size 每帧变，保留 1 次转换/翼（不是每角一次）。
"""
import io

NL = chr(10)
P = 'sim/boss_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if CRL in s else (CRL if False else NL)  # placeholder
CR = '\r\n' if '\r\n' in s else NL

VEC = NL.join([
 '',
 '/* ---- 渲染用 float 镜像（几何静态，只在建 boss 时填一次）----',
 ' * 为什么需要：板端 (float)int64 是 libgcc 的 __floatdisf（软件、上百周期），',
 ' * 而 boss 渲染每帧要做几百次这样的转换（每翼 6 个角 + size）。',
 ' * 转成 float 后渲染循环里全是硬件单精度运算。 */',
 '#define BRL_PT  6      /* 骨架点上限（posNum <= TREE_MAX_LENGTH = 5）*/',
 '#define BRL_W   5      /* wing 段上限（TREE_MAX_LENGTH）*/',
 '#define BRL_EW  3      /* eWing 段上限（BATTERY_MAX = 3）*/',
 'typedef struct {',
 '    float p[BRL_PT][3];      /* 骨架点（x, y, z），y 用原值，渲染时取负 */',
 '    float w[BRL_W][2][3];    /* wing 角偏移 */',
 '    float ew[BRL_EW][2][3];  /* eWing 角偏移 */',
 '    int posNum, epNum, wingNum, ewingNum;',
 '} BossRL;',
 'BossRL g_brl[BATTERY_GROUP_MAX];',
 '',
 'static float fq_of(fix_t v) { return (float)(v >> 16) * (1.0f / 4294967296.0f); }',
 '',
 'void boss_render_build(void)',
 '{',
 '    int t, j, i, k;',
 '    for (t = 0; t < BATTERY_GROUP_MAX; t++) {',
 '        BossTree* bt = &bossShape.tree[t];',
 '        BossRL* rl = &g_brl[t];',
 '        rl->posNum = bt->posNum; rl->epNum = bt->epNum;',
 '        rl->wingNum = bt->wing[0].wingNum;',
 '        rl->ewingNum = bt->eWing[0].wingNum;',
 '        for (j = 0; j < BRL_PT && j < TREE_MAX_LENGTH; j++) {',
 '            rl->p[j][0] = fq_of(bt->x[j]);',
 '            rl->p[j][1] = fq_of(bt->y[j]);',
 '            rl->p[j][2] = fq_of(bt->z[j]);',
 '        }',
 '        for (j = 0; j < BRL_W && j < TREE_MAX_LENGTH; j++)',
 '            for (i = 0; i < 2; i++)',
 '                for (k = 0; k < 3; k++)',
 '                    rl->w[j][i][k] = fq_of(k == 0 ? bt->wing[j].x[i][0] /*unused*/ : 0);',
 '        /* 上面那行只是为了占位；真正的 wing 偏移在下面按 (i,j) 显式展开 */',
 '        for (j = 0; j < BRL_W && j < TREE_MAX_LENGTH; j++)',
 '            for (i = 0; i < 2; i++) {',
 '                rl->w[j][i][0] = fq_of(bt->wing[j].x[i][0]);',
 '                rl->w[j][i][1] = fq_of(bt->wing[j].y[i][0]);',
 '                rl->w[j][i][2] = fq_of(bt->wing[j].z[i][0]);',
 '            }',
 '        for (j = 0; j < BRL_EW; j++)',
 '            for (i = 0; i < 2; i++) {',
 '                rl->ew[j][i][0] = fq_of(bt->eWing[j].x[i][0]);',
 '                rl->ew[j][i][1] = fq_of(bt->eWing[j].y[i][0]);',
 '                rl->ew[j][i][2] = fq_of(bt->eWing[j].z[i][0]);',
 '            }',
 '    }',
 '}',
 ''])
assert 'BossRL g_brl' not in s
# 插到 createBoss 结束前：找 "bossTimer = 0;\n}" 的第一处（createBoss 结尾）
idx = s.find('    bossTimer = 0;\n}')
if idx < 0:
    idx = s.find('    bossTimer = 0;' + CR + '}')
assert idx > 0, 'createBoss 结尾'
s = s[:idx] + '    bossTimer = 0;\n    boss_render_build();\n}' + s[idx + len('    bossTimer = 0;\n}'):]
# 追加 BossRL 定义到文件里 setBossWing 之后
anchor = 'static void setBossWing(BossWing* lw, BossWing* rw, int size, int num)'
j = s.find(anchor)
assert j > 0
# 找该函数结束
j2 = s.find(CR + '}' + CR, j)
assert j2 > 0
s = s[:j2 + 3] + VEC.replace(NL, CR) + s[j2 + 3:]
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok: BossRL + boss_render_build')
