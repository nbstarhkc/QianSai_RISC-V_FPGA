#pragma once
// SGDK-compatible surface for porting quantum-burst (MIT) to the Ti60 board.
//
// Fixed-point semantics are copied from SGDK (MIT): fix32 has 22 integer + 10
// fractional bits, fix16 has 10 integer + 6 fractional bits, muls is a plain
// 16x16->32 multiply and divs is integer division, so the game's arithmetic is
// reproduced bit-for-bit.
#include <stdint.h>
#include <stddef.h>

typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef signed short s16;
typedef unsigned int u32;
typedef signed int s32;

typedef int bool;
#define TRUE 1
#define FALSE 0
#ifndef NULL
#define NULL ((void*)0)
#endif
extern const u16 palette_black[16];

typedef s16 fix16;
typedef s32 fix32;
typedef fix16 f16;
typedef fix32 f32;
typedef s16 fastfix16;
typedef s32 fastfix32;

#define FIX32_INT_BITS 22
#define FIX32_FRAC_BITS (32 - FIX32_INT_BITS)
#define FIX32_INT_MASK ((fix32)(((1u << FIX32_INT_BITS) - 1u) << FIX32_FRAC_BITS))
#define FIX32_FRAC_MASK ((1 << FIX32_FRAC_BITS) - 1)
#define FIX32(value) ((fix32)((value) * (1 << FIX32_FRAC_BITS)))

#define FIX16_INT_BITS 10
#define FIX16_FRAC_BITS (16 - FIX16_INT_BITS)
#define FIX16_INT_MASK (((1 << FIX16_INT_BITS) - 1) << FIX16_FRAC_BITS)
#define FIX16_FRAC_MASK ((1 << FIX16_FRAC_BITS) - 1)
#define FIX16(value) ((fix16)((value) * (1 << FIX16_FRAC_BITS)))
#define FASTFIX16(value) ((fastfix16)((value) * (1 << (16 - 8))))

static inline s32 F32_toInt(fix32 v) { return v >> FIX32_FRAC_BITS; }
static inline s32 F32_toRoundedInt(fix32 v) { return F32_toInt(v + (FIX32(0.5) - 1)); }
static inline fix32 F32_mul(fix32 a, fix32 b) { return (a >> (FIX32_FRAC_BITS / 2)) * (b >> (FIX32_FRAC_BITS / 2)); }
static inline fix32 F32_div(fix32 a, fix32 b) { return (fix32)((u32)a << (FIX32_FRAC_BITS / 2)) / (b >> (FIX32_FRAC_BITS / 2)); }
static inline fix32 F32_avg(fix32 a, fix32 b) { return (a + b) >> 1; }
static inline fix32 F32_int(fix32 v) { return v & FIX32_INT_MASK; }
static inline fix32 F32_round(fix32 v) { return F32_int(v + (FIX32(0.5) - 1)); }
static inline fix32 F32_frac(fix32 v) { return v & FIX32_FRAC_MASK; }
static inline fix16 F32_toFix16(fix32 v) { return (fix16)(v >> (FIX32_FRAC_BITS - FIX16_FRAC_BITS)); }
static inline fix32 F16_toFix32(fix16 v) { return (fix32)v * (1 << (FIX32_FRAC_BITS - FIX16_FRAC_BITS)); }

static inline s16 F16_toInt(fix16 v) { return v >> FIX16_FRAC_BITS; }
static inline s16 F16_toRoundedInt(fix16 v) { return F16_toInt(v + (FIX16(0.5) - 1)); }
static inline fix16 F16_mul(fix16 a, fix16 b) { return (fix16)(((s32)a * b) >> FIX16_FRAC_BITS); }
static inline fix16 F16_div(fix16 a, fix16 b) { return (fix16)(((s32)a * (1 << FIX16_FRAC_BITS)) / b); }
static inline fix16 F16_avg(fix16 a, fix16 b) { return (fix16)((a + b) >> 1); }

#define min(X, Y) (((X) < (Y)) ? (X) : (Y))
#define max(X, Y) (((X) > (Y)) ? (X) : (Y))
#define clamp(X, L, H) (min(max((X), (L)), (H)))
#define abs(X) (((X) < 0) ? -(X) : (X))

typedef struct { fix32 x, y; } V2f32;
typedef struct { s32 x, y; } V2s32;
typedef struct { s16 x, y; } V2s16;
typedef struct { u16 x, y; } V2u16;

typedef enum { HIDDEN = 0, VISIBLE = 1 } SpriteVisibility;

// ---- SGDK API used by the game ----
#define IS_PAL_SYSTEM FALSE
#define DMA 0
#define BG_B 0
#define BG_A 1
#define PAL0 0
#define PAL1 1
#define PAL2 2
#define PAL3 3
#define TILE_ATTR(pal, prio, fv, fh) ((u16)(((pal) << 13) | (((prio) ? 1 : 0) << 15) | (((fv) ? 1 : 0) << 12) | (((fh) ? 1 : 0) << 11)))

#define BUTTON_UP 0x0001
#define BUTTON_DOWN 0x0002
#define BUTTON_LEFT 0x0004
#define BUTTON_RIGHT 0x0008
#define BUTTON_A 0x0040
#define BUTTON_START 0x0080

#define JOY_1 0

// sprite / map / palette / vdp / system surface
typedef struct { const u16* data; } Palette;

typedef struct {
    const u32* atlas;      // ARGB8888 sheet, (frameW*cols) x (frameH*rows)
    const u32* atlasF;     // same layout, each frame flipped vertically
    u16 w, h;              // logical sprite size used by the game's math
    u16 frameW, frameH;    // frame size actually blitted
    u8 cols, rows;         // frames per animation, number of animations
    const Palette* palette;
} SpriteDefinition;

typedef struct { void* dummy; } Map;

#define SPR_FLAG_AUTO_VRAM_ALLOC 0
#define SPR_FLAG_AUTO_TILE_UPLOAD 0
#define SPR_FLAG_AUTO_VISIBILITY 0

typedef struct {
    const SpriteDefinition* def;
    s16 x, y;
    u8 anim, frame;
    u8 visible, vflip;
    u8 used;
} Sprite;

void SPR_init(void);
Sprite* SPR_addSpriteSafe(const SpriteDefinition* def, s16 x, s16 y, u16 attr);
Sprite* SPR_addSpriteExSafe(const SpriteDefinition* def, s16 x, s16 y, u16 attr, u16 flags);
void SPR_releaseSprite(Sprite* s);
void SPR_setPosition(Sprite* s, s16 x, s16 y);
void SPR_setAnim(Sprite* s, u16 anim);
void SPR_setAnimAndFrame(Sprite* s, u16 anim, u16 frame);
void SPR_setVisibility(Sprite* s, bool visible);
void SPR_setVFlip(Sprite* s, bool flip);
bool SPR_isVisible(const Sprite* s, bool recompute);
void SPR_update(void);

Map* MAP_create(const void* def, u16 plane, u16 attr);
void MAP_scrollTo(Map* m, s32 x, s32 y);
void MAP_release(Map* m);

void PAL_setPalette(u16 pal, const u16* data, u16 dma);
void PAL_setColor(u16 index, u16 color);
void PAL_fadeTo(u16 from, u16 to, const u16* pal, u16 numFrame, bool async);
void PAL_fadeInPalette(u16 pal, const u16* data, u16 numFrame, bool async);
void PAL_fadeOutPalette(u16 pal, u16 numFrame, bool async);
bool PAL_isDoingFade(void);

void VDP_init(void);
void VDP_setScreenWidth320(void);
void VDP_setScreenHeight224(void);
void VDP_setScreenHeight240(void);
u16 VDP_getScreenWidth(void);
u16 VDP_getScreenHeight(void);
void VDP_resetScreen(void);
void VDP_drawText(const char* text, u16 x, u16 y);
void VDP_clearText(u16 x, u16 y, u16 w);
void VDP_showFPS(bool a, u16 x, u16 y);
void VDP_showCPULoad(u16 x, u16 y);

u16 JOY_readJoypad(u16 joy);
/* Game-center patch: analogue left stick in Q8 screen space (x right, y down,
   magnitude <= 256). Zero when the player is on the keyboard or the stick is
   centred, so the original Genesis pad path stays untouched. */
void JOY_readAnalog(s16 *ax, s16 *ay);
void JOY_setEventHandler(void (*handler)(u16 joy, u16 changed, u16 state));

void SYS_doVBlankProcess(void);
void SYS_die(const char* location, const char* message);

void log(const char* fmt, ...);

void* memcpy(void* dst, const void* src, size_t n);
void* memset(void* dst, int c, size_t n);
size_t strlen(const char* s);
int sprintf(char* dst, const char* fmt, ...);
void* malloc(size_t size);
void free(void* p);
u32 getApproximatedDistance(s32 dx, s32 dy);
#define RGB24_TO_VDPCOLOR(color) ((u16)((((color) & 0xF80000u) >> 9) | (((color) & 0xF800u) >> 6) | (((color) & 0xF8u) >> 3)))

// ---- game-center integration (implemented by qb_hal.c) ----
// TRUE once the player asked to leave the game (Q / ESC in the launcher's
// unified input). qb/src/main.c loops until this is set, so the game center
// regains control without a reset.
bool qbShouldExit(void);

// The branch's entry point, renamed so the launcher can call it as a function.
// Returns to the caller once qbShouldExit() is TRUE.
int qbGameMain(bool _hardReset);

// Brings up the display path and uploads the game's art (called by VDP_init).
void qbPlatformInit(void);
