/* rr_rt.h — rRootage 热路径运行时（SoA/dense/Cmd池/绘制/碰撞）
 *
 * 玩法与像素语义不变。与 game_center 并行：本库可在 stream 固件中替换
 * foe_move_all / drawBullets 外环 / player_foe_hit 顺序优化。
 */
#ifndef ST_RR_RT_H
#define ST_RR_RT_H

#include "bullet_soa.h"
#include "drawlist.h"
#include "collide.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- dense live（替代 FOE_MAX 全池扫） ---- */
typedef struct StLive {
    int16_t idx[ST_MAX_BODY];
    int16_t n;
    uint8_t in[ST_MAX_BODY];
} StLive;

void st_live_init(StLive* L);
void st_live_add(StLive* L, int slot);
void st_live_del(StLive* L, int slot);

/* ---- Cmd 池 + 僵尸 BML ---- */
#define ST_CMD_MAX_IMPL 4
typedef struct StCmdSlot {
    uint8_t used;
    uint8_t n_impl;
    uint8_t n_live_impl;   /* 未 end 的 impl 数；0 可回收 */
    void*   impls;         /* BmlImpl*（由宿主提供存储） */
} StCmdSlot;

typedef struct StCmdPool {
    StCmdSlot slots[ST_MAX_BODY];
    int16_t   free_st[ST_MAX_BODY];
    int16_t   n_free;
    int16_t   n_used;
} StCmdPool;

void st_cmd_pool_init(StCmdPool* p);
int  st_cmd_alloc(StCmdPool* p);          /* 槽号，-1 失败 */
void st_cmd_free(StCmdPool* p, int slot);
/* 全部 impl end 后返回 1，并清 used（非 BATTERY 由调用方决定是否 free） */
int  st_cmd_all_end(const StCmdPool* p, int slot);
void st_cmd_note_impl_end(StCmdPool* p, int slot);

/* ---- 绘制：缓存角 + 同表达式 d2_shape ---- */
void st_draw_build(const BulletSoa* s, DrawList* out, float nominal[3]);
void st_draw_submit(const DrawList* out);   /* → d2_shape 同式，见 draw_submit.c */

/* ---- emit 矩阵/缩放缓存（emit_cell_ang 外环） ---- */
typedef struct StEmitCache {
    int32_t last_ang;
    int32_t last_sc_fix, last_inv_fix;
    int32_t last_ia, last_ib, last_ic, last_id;
    int32_t last_a, last_b, last_cc, last_d;
    uint32_t hits, misses;
} StEmitCache;

void st_emit_cache_init(StEmitCache* c);
/* 命中则填 a,b,cc,d,ia,ib,ic,id,sc_fix,inv_fix；返回 1=命中 */
int  st_emit_cache_mat(StEmitCache* c, int ang, float scale,
                       int32_t* a, int32_t* b, int32_t* cc, int32_t* d,
                       int32_t* ia, int32_t* ib, int32_t* ic, int32_t* id,
                       int32_t* sc_fix, int32_t* inv_fix);
int  st_ang_axis_aligned(int ang);   /* 0/256/512/768 */

/* ---- 碰撞：AABB 先行，IKA/GW 在后 ---- */
int st_ship_hit_aabb(const BulletSoa* s, int i, const StShip* ship);
/* 返回 1=吃掉。ika_gw_fn 可为 NULL（NORMAL）。 */
typedef int (*StIkaGwFn)(int slot, void* user);
int st_ship_hit_ordered(const BulletSoa* s, int i, const StShip* ship,
                        StIkaGwFn ika_gw, void* user);

/* ---- 实体：Shmup 脏矩形侧表 / ECS dense / Kit hit-set 池 ---- */
typedef struct StDirty2 {
    int16_t ox[2], oy[2];
    uint8_t dw[2], dh[2], drawn[2];
} StDirty2;

typedef struct StEcsDense {
    int16_t idx[256];
    int16_t n;
} StEcsDense;

#define ST_HITSET_BITS 384
#define ST_HITSET_WORDS 12
typedef struct StHitSet {
    uint32_t bits[ST_HITSET_WORDS];
} StHitSet;

void st_hitset_clear(StHitSet* s);
void st_hitset_set(StHitSet* s, int i);
int  st_hitset_test(const StHitSet* s, int i);

#ifdef __cplusplus
}
#endif
#endif
