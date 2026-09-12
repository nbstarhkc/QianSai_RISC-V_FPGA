#pragma once
#include "gba.h"

#define BULLET_MIN_X   48
#define BULLET_MAX_X   192
#define SCREEN_WIDTH   240
#define SCREEN_HEIGHT  160

typedef struct ranctx { u8 a, b, c, d; } ranctx;
extern ranctx randomsource;

extern int frame_delay;
extern int frame_time;
extern unsigned char stage_initialised;
extern u8 player_dead;
extern u8 player_x;
extern u8 player_y;
