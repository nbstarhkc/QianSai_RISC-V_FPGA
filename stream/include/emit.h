/* emit.h — 发射器：BML/规则只活在这里，子弹是纯物理体
 *
 * 旧架构每个 ACTIVE 弹挂解释器、每逻辑步 bml_impl_run。
 * 新架构：Emitter 按 turn 解释/求值，只在 create 时写一条 SpawnReq。
 * 子弹出生后不再进 VM；changeDir/changeSpeed 降为可选标量曲线（后续）。
 */
#ifndef ST_EMIT_H
#define ST_EMIT_H

#include "bullet_soa.h"

#define ST_EMIT_LIVE_MAX 64

typedef struct FireCmd {
    int32_t aim_deg;       /* 0..1023 逻辑角，与旧 foe_deg_to_unit 同空间 */
    int32_t spd;
    int32_t x, y;
    uint8_t shape, color;
    float   size_f;
    fix_t   speedRank;
    int32_t xRev;
    int32_t kind;          /* 1=active(还带脚本) 2=simple bullet */
} FireCmd;

typedef struct Emitter {
    u8  live;
    u8  pad_;
    int16_t slot;          /* 绑定的 battery body slot，-1 独立 */
    int32_t x, y;
    int32_t turn;          /* 当前 tick */
    int32_t next_fire;     /* 下次开火 tick */
    int32_t fire_period;
    int32_t fire_ways;
    int32_t base_aim;
    int32_t rank_q;        /* 弹速/密度缩放占位 */
    uint8_t shape, color;
    float   size_f;
    fix_t   speedRank;
    int32_t xRev;
    int32_t barrage;       /* 脚本 id，IR 阶段用 */
} Emitter;

typedef struct EmitSys {
    Emitter em[ST_EMIT_LIVE_MAX];
    int32_t n_em;
    uint32_t s_rand;       /* MSVC rand 状态（$rand） */
} EmitSys;

void st_emit_init(EmitSys* e);
int  st_emit_add(EmitSys* e, const Emitter* proto);
/* 一步：到点则产 way 发 SpawnReq 注入 SoA；返回本次 spawn 数 */
int  st_emit_step(EmitSys* e, BulletSoa* s, int turn);

/* $rand 与原版 rand_msvc 同式 */
void st_rand_seed(EmitSys* e, uint32_t seed);
int  st_rand(EmitSys* e);

#endif
