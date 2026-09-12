#pragma once
// Board-side HAL types for compiling Tigermoth's portable sources unchanged.
typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef signed short s16;
typedef unsigned int u32;
typedef signed int s32;

typedef int bool;
#define true 1
#define false 0

void SetPixel(int X, int Y, u8 Colour);

// OAM attribute macros with the same meaning as libgba's gba_sprites.h, so the
// game's sprite code can be written exactly as in the original.
#define OBJ_DISABLE        (1u << 9)
#define OBJ_Y(y)           ((u16)((y) & 0xFF))
#define OBJ_X(x)           ((u16)((x) & 0x1FF))
#define ATTR0_COLOR_16     (0u << 13)
#define ATTR0_SQUARE       (0u << 14)
#define ATTR1_SIZE_32      ((u16)(2u << 14))
#define OBJ_HFLIP          ((u16)(1u << 12))
#define OBJ_CHAR(c)        ((u16)((c) & 0x3FF))
#define ATTR2_PRIORITY(p)  ((u16)(((p) & 3u) << 10))

typedef struct { u16 attr0, attr1, attr2; } ObjAttr;
#define OAM ((volatile ObjAttr *)0x00378000u)
