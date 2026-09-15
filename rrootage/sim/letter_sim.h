/* letter_sim.h — letterrender.c / letterdata.h 的移植（HUD 点阵数字/字母）。
 *
 * 原版把每个字形表示成若干"笔画小方块"（spData[idx][i] = {x,y,size,length,deg}），
 * 用 drawBox 画实心方块拼出来 —— 没有贴图，所以移植后直接落成引擎的 SOLID 矩形
 * （d2_box），零新增素材。表本身来自原版 letterdata.h（一字未改）。
 */
#ifndef LETTER_SIM_H
#define LETTER_SIM_H

void letter_draw(int idx, int lx, int ly, int ltSize, int d, int r, int g, int b);
void letter_string(const char* str, int lx, int ly, int ltSize, int d, int r, int g, int b);
int  num_draw(int n, int x, int y, int s, int r, int g, int b);
int  num_draw_right(int n, int x, int y, int s, int r, int g, int b);
int  num_draw_center(int n, int x, int y, int s, int r, int g, int b);
int  time_draw_center(int n, int x, int y, int s, int r, int g, int b);

#endif
