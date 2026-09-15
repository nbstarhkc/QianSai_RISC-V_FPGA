# -*- coding: utf-8 -*-
"""draw_wing_engine / draw_ewing_engine / draw_boss_engine 改读 float 镜像。
- 翼板：`double sz` → float，角偏移用 bt->wing[j].f*（零 int64→float 转换）
- 骨架点/端点：用 bt->fp / bt->fex（y 仍取负，与原式同）
游戏逻辑不动（fix_t 数组仍由原代码更新）。
"""
import io

NL = chr(10)
P = 'sim/frame_sim.c'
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


# 1) draw_wing_engine
rep(NL.join([
 'static void draw_wing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
 '                             float x2, float y2, float z2, double sz)',
 '{',
 '    int i;',
 '    if (sz <= 0.001) return;',
 '    for (i = 0; i < bt->wing[j].wingNum; i++) {',
 '        float ax0 = (float)QD(bt->wing[j].x[i][0]), ay0 = (float)QD(bt->wing[j].y[i][0]), az0 = (float)QD(bt->wing[j].z[i][0]);',
 '        float ax1 = (float)QD(bt->wing[j].x[i][1]), ay1 = (float)QD(bt->wing[j].y[i][1]), az1 = (float)QD(bt->wing[j].z[i][1]);']),
 NL.join([
 'static void draw_wing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
 '                             float x2, float y2, float z2, float sz)',
 '{',
 '    int i;',
 '    if (sz <= 0.001f) return;',
 '    for (i = 0; i < bt->wing[j].wingNum; i++) {',
 '        /* 读 float 镜像：原来每角一次 (float)int64 = libgcc __floatdisf（软件）*/',
 '        float ax0 = bt->wing[j].fx[i][0], ay0 = bt->wing[j].fy[i][0], az0 = bt->wing[j].fz[i][0];',
 '        float ax1 = bt->wing[j].fx[i][1], ay1 = bt->wing[j].fy[i][1], az1 = bt->wing[j].fz[i][1];']),
 'draw_wing_engine float 镜像')

# 2) draw_ewing_engine
rep(NL.join([
 'static void draw_ewing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
 '                              float x2, float y2, float z2, double sz)',
 '{',
 '    int i;',
 '    if (sz <= 0.001) return;',
 '    for (i = 0; i < bt->eWing[j].wingNum; i++) {',
 '        float ax0 = (float)QD(bt->eWing[j].x[i][0]), ay0 = (float)QD(bt->eWing[j].y[i][0]), az0 = (float)QD(bt->eWing[j].z[i][0]);',
 '        float ax1 = (float)QD(bt->eWing[j].x[i][1]), ay1 = (float)QD(bt->eWing[j].y[i][1]), az1 = (float)QD(bt->eWing[j].z[i][1]);']),
 NL.join([
 'static void draw_ewing_engine(BossTree* bt, int j, float x1, float y1, float z1,',
 '                              float x2, float y2, float z2, float sz)',
 '{',
 '    int i;',
 '    if (sz <= 0.001f) return;',
 '    for (i = 0; i < bt->eWing[j].wingNum; i++) {',
 '        float ax0 = bt->eWing[j].fx[i][0], ay0 = bt->eWing[j].fy[i][0], az0 = bt->eWing[j].fz[i][0];',
 '        float ax1 = bt->eWing[j].fx[i][1], ay1 = bt->eWing[j].fy[i][1], az1 = bt->eWing[j].fz[i][1];']),
 'draw_ewing_engine float 镜像')

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done 阶段1')
