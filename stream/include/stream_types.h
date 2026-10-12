/* stream_types.h — bullet-stream 基础类型（定点 + SoA 容量） */
#ifndef STREAM_TYPES_H
#define STREAM_TYPES_H

#include <stdint.h>
#include <stddef.h>

typedef int64_t  fix_t;
typedef int32_t  s16p16_t;   /* 屏幕坐标 s16.16 */
typedef uint16_t u16;
typedef uint8_t  u8;

#define FIX_SHIFT 48
#define FIX_ONE   ((fix_t)1 << FIX_SHIFT)

/* 与原版场域一致（foe_sim.h） */
#define ST_DIV            1024
#define ST_FIELD_SCREEN   10000
#define ST_FIELD_W_8      (320 << 8)
#define ST_FIELD_H_8      (480 << 8)
#define ST_HIT_W2         90000          /* SHIP_HIT_WIDTH = 300*300 */
#define ST_AABB           8000
#define ST_MAX_BODY       1024
#define ST_MAX_EMITTER    64
#define ST_BULLET_TYPES   3
#define ST_COLORS         4

#define ST_SCREEN_W       640
#define ST_SCREEN_H       360
/* 世界 → 屏幕（与 draw2 w2sx/z=0 同构）：sx = 320 + wx * D2_PX
 * wx = x / 10000。D2_PX 在旧树为 480/640 = 0.75 → 世界 x 单位是 1/10000 屏幕像素。
 * 这里统一用 s16.16：
 *   sx16 = 320<<16 + (x * ST_W2S_NUM) / ST_W2S_DEN
 * 使绘制不再走 float 除。 */
#define ST_W2S_NUM        48             /* 0.75 * 64 保持精度 */
#define ST_W2S_DEN        (ST_FIELD_SCREEN * 64 / 48)  /* 10000*64/48 */
/* 展开：sx16 = 320*65536 + x * 48 * 65536 / (10000*64/48)
 * 实现里用 64 位一步算完，避免溢出。 */

#ifndef ST_INLINE
#define ST_INLINE static inline
#endif

#endif /* STREAM_TYPES_H */
