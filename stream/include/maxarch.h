/* maxarch.h — 第一性原理弹体/绘制/发射 API */
#ifndef ST_MAXARCH_H
#define ST_MAXARCH_H

#include <stdint.h>
#include "stream_types.h"
#include "max_csr.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_BODY 1024
#define MAX_EMIT 32

/* BRAM/scratch 布局：32B/弹热包，顺序流 */
typedef struct MaxBody {
    int32_t x, y, px, py;
    int32_t mx, my, vx, vy;
    int32_t d, spd;
    int32_t xRev;
    fix_t   speedRank;   /* 0 = 静止（合法，不得改写成 FIX_ONE） */
    float   size_f;
    uint8_t shape, color, kind, live;
    uint8_t slow_cnt;
} MaxBody;

typedef struct MaxWorld {
    MaxBody body[MAX_BODY];
    int16_t live_idx[MAX_BODY];
    int16_t n_live;
    int32_t free_st[MAX_BODY];
    int16_t n_free;
    /* 自机一点 + AABB 半宽 */
    int32_t ship_x, ship_y;
    int32_t ship_inv;
    int32_t ship_lives;
    /* 统计 */
    int32_t n_step, n_oob, n_slow, n_hit;
} MaxWorld;

typedef struct MaxDraw {
    int32_t x, y;        /* 世界，提交用与旧相同 float 除 */
    int16_t ang;
    float   size_f;
    uint8_t shape, color;
    int32_t cnt;
} MaxDraw;

typedef struct MaxDrawList {
    MaxDraw items[MAX_BODY];
    int32_t n;
} MaxDrawList;

/* 发射事件：BML/Emitter 只产生这个，活弹不再进 VM */
typedef struct MaxSpawn {
    int32_t x, y, d, spd, vx, vy, xRev;
    fix_t   speedRank;
    float   size_f;
    uint8_t shape, color, kind;
} MaxSpawn;

typedef struct MaxEmitter {
    uint8_t live;
    uint8_t shape, color;
    int16_t pad_;
    int32_t x, y;
    int32_t next_turn, period, ways, aim;
    float   size_f;
    fix_t   speedRank;
    int32_t xRev;
} MaxEmitter;

void max_world_init(MaxWorld* w);
int  max_spawn(MaxWorld* w, const MaxSpawn* s);
void max_kill(MaxWorld* w, int slot);

/* 纯物理一步：积分 + 慢速 + 出界 + 自机 AABB/扫掠。返回活弹数。 */
int  max_step(MaxWorld* w);

/* DrawList：只读活弹 */
void max_draw_build(const MaxWorld* w, MaxDrawList* out);

/* Emitter：到点批量 spawn */
void max_emit_init(MaxEmitter* e);
int  max_emit_step(MaxEmitter* em, int n_em, MaxWorld* w, int turn);

/* 批提交：同 cell 连续段共享矩阵（见 max_draw.c） */
typedef void (*MaxSubmitFn)(const MaxDraw* d, void* user);
void max_draw_submit_batched(const MaxDrawList* dl, MaxSubmitFn fn, void* user);

#ifdef __cplusplus
}
#endif
#endif
