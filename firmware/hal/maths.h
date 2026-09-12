#pragma once
#include "gba.h"
int sini(int degrees);
int cosi(int degrees);
int directionto_points(u8 x1, u8 y1, u8 x2, u8 y2);
int directionto(int x, int y);
void raninit(u8 seed);
u8 ranval(void);
